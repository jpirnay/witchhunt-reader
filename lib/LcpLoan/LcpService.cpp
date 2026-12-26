#include "LcpService.h"

#include <HeapFit.h>
#include <Memory.h>
#include <StreamingJsonParser.h>

#include <cstdlib>
#include <cstring>

namespace lcp {

namespace {

constexpr size_t MAX_DEVICE_ID = 64;
// A base64 field of a wrapped key: 32 bytes are 44 characters, so anything longer is not one.
constexpr size_t MAX_WRAPPED_FIELD = 64;

// Keeps the key the next value belongs to in Ctx::pending: these answers' keys say what each value is
// wherever it sits.
template <typename Ctx>
void rememberKey(void* ud, const char* key, const size_t len) {
  auto& c = *static_cast<Ctx*>(ud);
  const size_t n = len < sizeof(c.pending) - 1 ? len : sizeof(c.pending) - 1;
  memcpy(c.pending, key, n);
  c.pending[n] = '\0';
}

bool isPlainToken(const std::string& s) {
  if (s.empty() || s.size() > MAX_DEVICE_ID) return false;
  for (const char c : s) {
    const bool ok =
        (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
    if (!ok) return false;
  }
  return true;
}

// Runs callbacks over json with ctx, which keeps the key of the value at hand (Ctx::pending) and the
// depth: false unless json is one whole document. A cut-off answer can hold every field the reader
// wants and still be no answer. The tokenizer's buffer goes on the heap: this runs on the loop task.
template <typename Ctx>
bool scan(const std::string& json, Ctx& ctx, JsonCallbacks callbacks) {
  callbacks.ctx = &ctx;
  callbacks.onKey = rememberKey<Ctx>;
  callbacks.onObjectStart = callbacks.onArrayStart = [](void* ud) {
    auto& c = *static_cast<Ctx*>(ud);
    ++c.depth;
    c.opened = true;
  };
  callbacks.onObjectEnd = callbacks.onArrayEnd = [](void* ud) { --static_cast<Ctx*>(ud)->depth; };
  const auto parser = makeUniqueNoThrow<StreamingJsonParser>(callbacks);
  if (!parser) return false;
  parser->feed(json.data(), json.size());
  return !parser->hasError() && ctx.opened && ctx.depth == 0;
}

}  // namespace

std::string base64(const uint8_t* data, const size_t len) {
  static constexpr char ALPHABET[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve((len + 2) / 3 * 4);
  for (size_t i = 0; i < len; i += 3) {
    const uint32_t b0 = data[i];
    const uint32_t b1 = i + 1 < len ? data[i + 1] : 0;
    const uint32_t b2 = i + 2 < len ? data[i + 2] : 0;
    const uint32_t bits = (b0 << 16) | (b1 << 8) | b2;
    out += ALPHABET[(bits >> 18) & 0x3F];
    out += ALPHABET[(bits >> 12) & 0x3F];
    out += i + 1 < len ? ALPHABET[(bits >> 6) & 0x3F] : '=';
    out += i + 2 < len ? ALPHABET[bits & 0x3F] : '=';
  }
  return out;
}

std::string hex(const uint8_t* data, const size_t len) {
  static constexpr char DIGITS[] = "0123456789abcdef";
  std::string out;
  out.reserve(len * 2);
  for (size_t i = 0; i < len; ++i) {
    out += DIGITS[data[i] >> 4];
    out += DIGITS[data[i] & 0x0F];
  }
  return out;
}

std::string enrollRequest(const char* releaseKey, const uint8_t (&publicKey)[32]) {
  // The release key is a constant of the build, a plain token: nothing in it needs escaping.
  std::string request = "{\"release_key\":\"";
  request += releaseKey;
  request += "\",\"pubkey\":\"";
  request += base64(publicKey, sizeof(publicKey));
  request += "\"}";
  return request;
}

bool parseEnrollResponse(const std::string& response, std::string* deviceId) {
  struct Ctx {
    char pending[16] = {0};
    int depth = 0;
    bool opened = false;
    std::string id;
  } ctx;
  JsonCallbacks callbacks{};
  callbacks.onString = [](void* ud, const char* value, const size_t len) {
    auto& c = *static_cast<Ctx*>(ud);
    if (strcmp(c.pending, "device_id") == 0 && len <= MAX_DEVICE_ID) c.id.assign(value, len);
  };
  if (!scan(response, ctx, callbacks) || !isPlainToken(ctx.id)) return false;
  *deviceId = std::move(ctx.id);
  return true;
}

std::string unlockRequest(const std::string& deviceId, const std::string& userKeyHex, const std::string& license) {
  // device_id passed parseEnrollResponse()'s token check and the user key is hex; the license is
  // JSON that parseLicense() read whole, sent as it came.
  std::string request;
  if (!heapReserveFor(request, license.size() + deviceId.size() + userKeyHex.size() + 48)) return {};
  request += "{\"device_id\":\"";
  request += deviceId;
  request += "\",\"user_key\":\"";
  request += userKeyHex;
  request += "\",\"license\":";
  request += license;
  request += '}';
  return request;
}

bool parseUnlockResponse(const std::string& response, WrappedKey* key, int64_t* expiresAt) {
  struct Ctx {
    char pending[16] = {0};
    int depth = 0;
    bool opened = false;
    WrappedKey* out = nullptr;
    int64_t expires = 0;
  } ctx;
  *key = WrappedKey{};
  ctx.out = key;
  JsonCallbacks callbacks{};
  callbacks.onString = [](void* ud, const char* value, const size_t len) {
    const auto& c = *static_cast<const Ctx*>(ud);
    if (len > MAX_WRAPPED_FIELD) return;
    if (strcmp(c.pending, "epk") == 0) c.out->epk.assign(value, len);
    if (strcmp(c.pending, "iv") == 0) c.out->iv.assign(value, len);
    if (strcmp(c.pending, "ct") == 0) c.out->ct.assign(value, len);
    if (strcmp(c.pending, "tag") == 0) c.out->tag.assign(value, len);
  };
  callbacks.onNumber = [](void* ud, const char* value, size_t) {
    auto& c = *static_cast<Ctx*>(ud);
    if (strcmp(c.pending, "expires") == 0) c.expires = strtoll(value, nullptr, 10);
  };
  if (!scan(response, ctx, callbacks) || key->epk.empty() || key->iv.empty() || key->ct.empty() || key->tag.empty()) {
    return false;
  }
  *expiresAt = ctx.expires > 0 ? ctx.expires : 0;
  return true;
}

}  // namespace lcp
