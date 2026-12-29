// Speicher der C++-Teile (KH2-Figuren) im linearen Bereich: der normale Heap darf nicht ueber 0x09000000 hinaus
// wachsen, weil dort DS-Adressen beginnen. Kleine Stuecke kommen aus Vorraeten je Groesse, grosse direkt.
#include <3ds.h>
#include <cstddef>
#include <new>

namespace {
constexpr std::size_t kStep = 16, kClasses = 128, kChunk = 0x10000; // bis 2048 Bytes
struct Free { Free *next; };
Free *lists[kClasses + 1];
char *chunk;
std::size_t left;
LightLock lock = 1; // frei (LightLock_Init), schon vor den statischen Objekten
struct Header { u32 size_class, pad[3]; }; // haelt die Ausrichtung auf 16

void *get(std::size_t n)
{
    const std::size_t c = (n + sizeof(Header) + kStep - 1) / kStep;
    char *p;
    if (c > kClasses) {
        p = static_cast<char *>(linearAlloc(n + sizeof(Header)));
        if (p == nullptr) return nullptr;
        reinterpret_cast<Header *>(p)->size_class = 0;
        return p + sizeof(Header);
    }
    if (lists[c] != nullptr) {
        p = reinterpret_cast<char *>(lists[c]);
        lists[c] = lists[c]->next;
    } else {
        if (left < c * kStep) {
            char *const more = static_cast<char *>(linearAlloc(kChunk));
            if (more == nullptr) return nullptr;
            chunk = more;
            left = kChunk;
        }
        p = chunk;
        chunk += c * kStep;
        left -= c * kStep;
    }
    reinterpret_cast<Header *>(p)->size_class = c;
    return p + sizeof(Header);
}
} // namespace

void *operator new(std::size_t n)
{
    LightLock_Lock(&lock);
    void *const p = get(n);
    LightLock_Unlock(&lock);
    if (p == nullptr) throw std::bad_alloc();
    return p;
}
void operator delete(void *p) noexcept
{
    if (p == nullptr) return;
    char *const at = static_cast<char *>(p) - sizeof(Header);
    const u32 c = reinterpret_cast<Header *>(at)->size_class;
    LightLock_Lock(&lock);
    if (c == 0) {
        linearFree(at);
    } else {
        reinterpret_cast<Free *>(at)->next = lists[c];
        lists[c] = reinterpret_cast<Free *>(at);
    }
    LightLock_Unlock(&lock);
}
void *operator new[](std::size_t n) { return operator new(n); }
void operator delete[](void *p) noexcept { operator delete(p); }
void operator delete(void *p, std::size_t) noexcept { operator delete(p); }
void operator delete[](void *p, std::size_t) noexcept { operator delete(p); }
