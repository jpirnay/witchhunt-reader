#include "HeapMeter.h"

#include <HalStorage.h>
#include <malloc.h>

#include <algorithm>
#include <cstdlib>
#include <new>

namespace {
bool metering = false;
bool refusing = false;
long live = 0;
long most = 0;

void* take(const std::size_t size) {
  void* const p = std::malloc(size ? size : 1);
  if (p != nullptr && metering && HalFile::atWork == 0) {
    live += static_cast<long>(malloc_usable_size(p));
    most = std::max(most, live);
  }
  return p;
}

void give(void* p) {
  if (p != nullptr && metering && HalFile::atWork == 0) live -= static_cast<long>(malloc_usable_size(p));
  std::free(p);
}
}  // namespace

HeapMeter::HeapMeter() {
  live = most = 0;
  metering = true;
}
HeapMeter::~HeapMeter() { metering = refusing = false; }
size_t HeapMeter::peak() { return static_cast<size_t>(std::max(0L, most)); }
size_t HeapMeter::held() { return static_cast<size_t>(std::max(0L, live)); }
void HeapMeter::refuse(const bool on) { refusing = on; }

void* operator new(const std::size_t size) {
  if (void* p = take(size)) return p;
  throw std::bad_alloc();
}
void* operator new[](const std::size_t size) { return ::operator new(size); }
void* operator new(const std::size_t size, const std::nothrow_t&) noexcept { return refusing ? nullptr : take(size); }
void* operator new[](const std::size_t size, const std::nothrow_t&) noexcept { return refusing ? nullptr : take(size); }
void operator delete(void* p) noexcept { give(p); }
void operator delete[](void* p) noexcept { give(p); }
void operator delete(void* p, std::size_t) noexcept { give(p); }
void operator delete[](void* p, std::size_t) noexcept { give(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { give(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { give(p); }
