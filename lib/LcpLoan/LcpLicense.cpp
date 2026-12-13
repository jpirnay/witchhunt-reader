#include "LcpLicense.h"

#include <Memory.h>
#include <StreamingJsonParser.h>
#include <Utf8.h>

#include <cstring>

namespace lcp {

namespace {

// The strings the reader wants sit at known places: the scan keeps the key that opened each
// container and matches (depth, parents, key). Links, signature and user fields are skipped.
struct ParseCtx {
  static constexpr int MAX_DEPTH = 8;
  License* out = nullptr;
  char pending[32] = {0};
  char parent[MAX_DEPTH][32] = {{0}};
  int depth = 0;

  const char* parentAt(const int d) const { return (d >= 0 && d < MAX_DEPTH) ? parent[d] : ""; }
};

void assignCapped(std::string& target, const char* value, const size_t len, const size_t cap) {
  target.assign(value, len < cap ? len : cap);
}

void onKey(void* ud, const char* key, const size_t len) {
  auto& ctx = *static_cast<ParseCtx*>(ud);
  const size_t n = len < sizeof(ctx.pending) - 1 ? len : sizeof(ctx.pending) - 1;
  memcpy(ctx.pending, key, n);
  ctx.pending[n] = '\0';
}

void onContainerStart(void* ud) {
  auto& ctx = *static_cast<ParseCtx*>(ud);
  if (ctx.depth < ParseCtx::MAX_DEPTH) memcpy(ctx.parent[ctx.depth], ctx.pending, sizeof(ctx.pending));
  ctx.depth++;
  ctx.pending[0] = '\0';
}

void onContainerEnd(void* ud) {
  auto& ctx = *static_cast<ParseCtx*>(ud);
  if (ctx.depth > 0) ctx.depth--;
}

void onString(void* ud, const char* value, const size_t len) {
  auto& ctx = *static_cast<ParseCtx*>(ud);
  License& lic = *ctx.out;
  const char* key = ctx.pending;
  switch (ctx.depth) {
    case 1:  // the license object
      if (strcmp(key, "id") == 0) assignCapped(lic.id, value, len, 256);
      if (strcmp(key, "provider") == 0) assignCapped(lic.provider, value, len, 256);
      break;
    case 2:
      if (strcmp(ctx.parentAt(1), "encryption") == 0 && strcmp(key, "profile") == 0) {
        assignCapped(lic.profile, value, len, 128);
      }
      break;
    case 3:
      if (strcmp(ctx.parentAt(1), "encryption") != 0) break;
      if (strcmp(ctx.parentAt(2), "content_key") == 0 && strcmp(key, "encrypted_value") == 0) {
        lic.hasContentKey = len > 0;
      } else if (strcmp(ctx.parentAt(2), "user_key") == 0) {
        if (strcmp(key, "key_check") == 0) lic.hasKeyCheck = len > 0;
        if (strcmp(key, "text_hint") == 0) assignCapped(lic.hint, value, len, 256);
      }
      break;
    default:
      break;
  }
}

// A text hint longer than the token buffer: its start is still the prompt.
void onStringOverflow(void* ud, const char* prefix, const size_t len) {
  const auto& ctx = *static_cast<const ParseCtx*>(ud);
  if (ctx.depth == 3 && strcmp(ctx.parentAt(1), "encryption") == 0 && strcmp(ctx.parentAt(2), "user_key") == 0 &&
      strcmp(ctx.pending, "text_hint") == 0) {
    const int n = utf8SafeTruncateBuffer(prefix, static_cast<int>(len < 256 ? len : 256));
    ctx.out->hint.assign(prefix, static_cast<size_t>(n));
  }
}

}  // namespace

bool parseLicense(const char* json, const size_t len, License* out) {
  *out = License{};
  ParseCtx ctx;
  ctx.out = out;
  JsonCallbacks callbacks{};
  callbacks.ctx = &ctx;
  callbacks.onKey = onKey;
  callbacks.onString = onString;
  callbacks.onObjectStart = onContainerStart;
  callbacks.onObjectEnd = onContainerEnd;
  callbacks.onArrayStart = onContainerStart;
  callbacks.onArrayEnd = onContainerEnd;
  callbacks.onStringOverflow = onStringOverflow;
  // Its token buffer is half a KB: the heap, not the loop task's stack.
  const auto parser = makeUniqueNoThrow<StreamingJsonParser>(callbacks);
  if (!parser) return false;
  parser->feed(json, len);
  return !parser->hasError() && ctx.depth == 0 && out->valid();
}

}  // namespace lcp
