// A std::vector for the translator's short lists: the first N elements live in the object itself, only a longer list asks
// for memory. Most lists of the translator (the operands of an instruction, the words of a SPIR-V instruction being
// put together) have one to eight elements, and asking for memory for each was two thirds of its time (2026-12-19).
// For trivially copyable types. The calls are std::vector's; what is not here is not used.

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <type_traits>
#include <vector>

namespace machlator::gfx::metal {

template <typename T, uint32_t N>
class SmallVec {
    static_assert(std::is_trivially_copyable_v<T> && std::is_trivially_destructible_v<T> && N > 0);

public:
    using value_type = T;
    using size_type = size_t;
    using difference_type = std::ptrdiff_t;
    using reference = T&;
    using const_reference = const T&;
    using iterator = T*;
    using const_iterator = const T*;

    SmallVec() noexcept {}
    SmallVec(std::initializer_list<T> l) { append(l.begin(), l.size()); }
    template <std::forward_iterator It>
    SmallVec(It first, It last) { insert(end(), first, last); }
    SmallVec(const std::vector<T>& v) { append(v.data(), v.size()); }
    SmallVec(const SmallVec& o) { append(o.data_, o.size_); }
    SmallVec(SmallVec&& o) noexcept { steal(o); }
    ~SmallVec() { release(); }

    SmallVec& operator=(const SmallVec& o) {
        if (this != &o) assign(o.begin(), o.end());
        return *this;
    }
    SmallVec& operator=(SmallVec&& o) noexcept {
        if (this != &o) {
            release();
            steal(o);
        }
        return *this;
    }
    SmallVec& operator=(std::initializer_list<T> l) {
        size_ = 0;
        append(l.begin(), l.size());
        return *this;
    }

    size_t size() const { return size_; }
    size_t capacity() const { return cap_; }
    bool empty() const { return size_ == 0; }
    T* data() { return data_; }
    const T* data() const { return data_; }
    T* begin() { return data_; }
    T* end() { return data_ + size_; }
    const T* begin() const { return data_; }
    const T* end() const { return data_ + size_; }
    T& operator[](size_t i) { return data_[i]; }
    const T& operator[](size_t i) const { return data_[i]; }
    T& front() { return data_[0]; }
    const T& front() const { return data_[0]; }
    T& back() { return data_[size_ - 1]; }
    const T& back() const { return data_[size_ - 1]; }

    void clear() { size_ = 0; }
    void pop_back() { --size_; }
    void reserve(size_t n) {
        if (n > cap_) grow(n);
    }
    void push_back(T v) {  // by value: it may be an element of this list
        if (size_ == cap_) grow(size_t(size_) + 1);
        data_[size_++] = v;
    }
    template <typename... A>
    T& emplace_back(A&&... a) {
        push_back(T(static_cast<A&&>(a)...));
        return back();
    }
    void resize(size_t n, T v = T()) {
        reserve(n);
        for (size_t i = size_; i < n; ++i) data_[i] = v;
        size_ = static_cast<uint32_t>(n);
    }
    void assign(size_t n, T v) {
        size_ = 0;
        resize(n, v);
    }
    // The source must not be a part of this list (nor for insert).
    template <std::forward_iterator It>
    void assign(It first, It last) {
        size_ = 0;
        insert(end(), first, last);
    }
    template <std::forward_iterator It>
    T* insert(const T* at, It first, It last) {
        const size_t pos = static_cast<size_t>(at - data_), n = static_cast<size_t>(std::distance(first, last));
        reserve(size_ + n);
        if (pos < size_) std::memmove(static_cast<void*>(data_ + pos + n), data_ + pos, (size_ - pos) * sizeof(T));
        std::copy(first, last, data_ + pos);
        size_ += static_cast<uint32_t>(n);
        return data_ + pos;
    }
    T* insert(const T* at, T v) { return insert(at, &v, &v + 1); }
    T* erase(const T* first, const T* last) {
        T* to = data_ + (first - data_);
        std::memmove(static_cast<void*>(to), last, static_cast<size_t>(end() - last) * sizeof(T));
        size_ -= static_cast<uint32_t>(last - first);
        return to;
    }
    T* erase(const T* at) { return erase(at, at + 1); }

    friend bool operator==(const SmallVec& a, const SmallVec& b) { return std::equal(a.begin(), a.end(), b.begin(), b.end()); }

private:
    T* own() { return reinterpret_cast<T*>(store_); }
    void append(const T* p, size_t n) {
        reserve(size_ + n);
        if (n != 0) std::memcpy(static_cast<void*>(data_ + size_), p, n * sizeof(T));
        size_ += static_cast<uint32_t>(n);
    }
    void grow(size_t n) {
        n = std::max<size_t>(n, size_t(cap_) * 2);
        T* p = static_cast<T*>(::operator new(n * sizeof(T)));
        if (size_ != 0) std::memcpy(static_cast<void*>(p), data_, size_ * sizeof(T));
        release();
        data_ = p;
        cap_ = static_cast<uint32_t>(n);
    }
    void release() {
        if (data_ != own()) ::operator delete(data_);
    }
    void steal(SmallVec& o) {  // whatever this held is gone already
        size_ = o.size_;
        if (o.data_ == o.own()) {
            data_ = own();
            cap_ = N;
            if (size_ != 0) std::memcpy(store_, o.store_, size_ * sizeof(T));
        } else {
            data_ = o.data_;
            cap_ = o.cap_;
            o.data_ = o.own();
            o.cap_ = N;
        }
        o.size_ = 0;
    }

    T* data_ = own();
    uint32_t size_ = 0;
    uint32_t cap_ = N;
    alignas(T) unsigned char store_[N * sizeof(T)];
};

// The words of one SPIR-V instruction while they are put together.
using Words = SmallVec<uint32_t, 10>;

}  // namespace machlator::gfx::metal
