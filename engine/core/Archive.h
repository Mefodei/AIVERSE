// Binary archive for deterministic save states (Simulation::serialize). One code path reads and writes:
// io(Archive&, T&) overloads list the fields of every type in a fixed order; integers are little-endian with
// a fixed width, so the bytes are identical on every platform and compiler (no struct memcpy, no padding).
// Reading checks bounds; a truncated or corrupt buffer sets ok() = false and yields zeros, never crashes.
#pragma once
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>
#include "ECS.h"
#include "Fixed.h"
#include "Hash.h"

namespace aiverse {

class Archive {
public:
    explicit Archive(std::string* out) : out_(out) {}
    explicit Archive(const std::string& in) : in_(&in) {}
    explicit Archive(Hasher& hash) : hash_(&hash) {}
    // Optional enclosing format context. UINT32_MAX means the current unversioned layout.
    // This value is not serialized by Archive itself; the owner reads/writes its version header.
    uint32_t formatVersion = UINT32_MAX;
    // Pre-integration planetary v11 contained terrain but omitted seat controllers.
    bool legacyPlanetV11 = false;
    // Pre-integration zone/wave archives omitted the native command timer vector.
    // Only the game module can identify the ambiguous position in the stream.
    enum class NativeTimers : uint8_t { Current, Encountered, LegacyAbsent };
    NativeTimers nativeTimers = NativeTimers::Current;
    // Module-declared hash layout of the state just read, for verification before migration.
    uint32_t moduleHashVersion = UINT32_MAX;
    // Numeric mode of the bytes (engine/core/NumericMode.h). Writers leave the build's mode. A reader sets the mode
    // its format header recorded: a float build then reads Real fields of a deterministic save from Q47.16 raw
    // values. Fixed fields are always Q47.16 raw; a deterministic build refuses float data in its format reader.
    NumericMode numericMode = kNumericMode;
    // Optional write-side trace (LivePatch component edits): the width of every primitive written, in order.
    // block() cannot be traced and sets traceBlocked. Never part of the bytes or the hash.
    std::vector<uint8_t>* trace = nullptr;
    bool traceBlocked = false;
    bool writing() const { return out_ != nullptr || hash_ != nullptr; }
    bool ok() const { return ok_; }
    void fail() { ok_ = false; }
    size_t remaining() const { return in_ ? in_->size() - pos_ : 0; }

    void bytes(uint64_t& v, int n) {
        if (trace && writing()) trace->push_back(uint8_t(n));
        if (out_) { for (int i = 0; i < n; ++i) out_->push_back(char((v >> (8 * i)) & 0xFF)); return; }
        if (hash_) { for(int i=0;i<n;++i) {uint8_t b=uint8_t(v>>(8*i));hash_->bytes(&b,1);} return; }
        if (!ok_ || size_t(n) > remaining()) { ok_ = false; v = 0; return; }
        v = 0;
        for (int i = 0; i < n; ++i) v |= uint64_t(uint8_t((*in_)[pos_ + size_t(i)])) << (8 * i);
        pos_ += size_t(n);
    }
    // Transfer a bounded versioned ECS payload without re-encoding each byte.
    void block(void* data,size_t n) {
        if(!ok_ || !n)return;
        if(trace && writing())traceBlocked=true;
        if(out_){out_->append(static_cast<const char*>(data),n);return;}
        if(hash_){hash_->bytes(data,n);return;}
        if(n>remaining()){ok_=false;return;}
        std::memcpy(data,in_->data()+pos_,n);pos_+=n;
    }
    // Length prefix of a container; when reading, rejects lengths the rest of the buffer cannot hold.
    uint32_t count(size_t n, size_t minBytesEach = 1) {
        uint64_t v = n;
        bytes(v, 4);
        if (!writing() && (v > remaining() / (minBytesEach ? minBytesEach : 1) + 1 || v > 0x7FFFFFFF)) { ok_ = false; return 0; }
        return uint32_t(v);
    }

    template <class T, class... R> void operator()(T& v, R&... rest);

private:
    std::string* out_ = nullptr;
    Hasher* hash_ = nullptr;
    const std::string* in_ = nullptr;
    size_t pos_ = 0;
    bool ok_ = true;
};

template <class T> requires(std::is_integral_v<T> || std::is_enum_v<T>)
void io(Archive& a, T& v) {
    if constexpr (std::is_same_v<T, bool>) {
        uint64_t u = v ? 1 : 0; a.bytes(u, 1); if (!a.writing()) v = u != 0;
    } else if constexpr (std::is_enum_v<T>) {
        using U = std::underlying_type_t<T>;
        U u = U(v); io(a, u); if (!a.writing()) v = T(u);
    } else {
        using U = std::make_unsigned_t<T>;
        uint64_t u = uint64_t(U(v)); a.bytes(u, int(sizeof(T))); if (!a.writing()) v = T(U(u));
    }
}
inline void io(Archive& a, Fixed& v) { io(a, v.raw); }
// Float numeric mode: 8 bytes of the IEEE double (bits()). Reading a deterministic stream converts Q47.16 exactly.
inline void io(Archive& a, FloatReal& v) {
    uint64_t u = a.writing() ? v.bits() : 0;
    a.bytes(u, 8);
    if (a.writing()) return;
    if (a.numericMode == NumericMode::Deterministic) v = Fixed::fromRaw(static_cast<int64_t>(u));
    else v = FloatReal::fromDouble(std::bit_cast<double>(u));
}
template <class S> void io(Archive& a, BasicVec2<S>& v) { io(a, v.x); io(a, v.y); }
template <class S> void io(Archive& a, BasicVec3<S>& v) { io(a, v.x); io(a, v.y); io(a, v.z); }
inline void io(Archive& a, Entity& e) { io(a, e.index); io(a, e.gen); }
inline void io(Archive& a, std::string& s) {
    uint32_t n = a.count(s.size());
    if (!a.writing()) s.assign(n, '\0');
    for (uint32_t i = 0; i < n && a.ok(); ++i) { uint8_t c = uint8_t(s[i]); io(a, c); s[i] = char(c); }
}
template <class T, size_t N> void io(Archive& a, T (&arr)[N]) { for (auto& x : arr) io(a, x); }
template <class A, class B> void io(Archive& a, std::pair<A, B>& p) { io(a, p.first); io(a, p.second); }
template <class T> void io(Archive& a, std::vector<T>& v) {
    uint32_t n = a.count(v.size());
    if (!a.writing()) v.assign(n, T{});
    for (uint32_t i = 0; i < n && a.ok(); ++i) io(a, v[i]);
}
template <class K, class V> void io(Archive& a, std::map<K, V>& m) {
    uint32_t n = a.count(m.size());
    if (a.writing()) { for (auto& [k, v] : m) { K kk = k; io(a, kk); io(a, v); } return; }
    m.clear();
    for (uint32_t i = 0; i < n && a.ok(); ++i) { K k{}; V v{}; io(a, k); io(a, v); m.emplace(std::move(k), std::move(v)); }
}

template <class T, class... R> void Archive::operator()(T& v, R&... rest) {
    io(*this, v);
    if constexpr (sizeof...(R) > 0) (*this)(rest...);
}

} // namespace aiverse
