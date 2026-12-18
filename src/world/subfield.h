#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#include "world/field.h"
#include "world/types.h"

namespace giga {

template <class T>
class SubField {
public:
    static constexpr std::uint32_t kNoPage = 0xFFFFFFFFu;

    SubField() : pageOf_(kMacroCells, kNoPage) {}

    // Источник жив: at()/paged() индексируют pageOf_ без проверки — таблица остаётся kMacroCells
    SubField(SubField&& o) noexcept
        : pageOf_(std::move(o.pageOf_)),
          pages_(std::move(o.pages_)),
          free_(std::move(o.free_)),
          remote_(std::move(o.remote_)) {
        o.revive_empty();
    }
    SubField& operator=(SubField&& o) noexcept {
        if (this == &o) return *this;
        pageOf_ = std::move(o.pageOf_);
        pages_ = std::move(o.pages_);
        free_ = std::move(o.free_);
        remote_ = std::move(o.remote_);
        o.revive_empty();
        return *this;
    }
    // Копия остаётся законной — объявленное перемещение удалило бы её неявную
    // версию, — но на пути выхода с этажа её больше нет.
    SubField(const SubField&) = default;
    SubField& operator=(const SubField&) = default;

    bool paged(std::size_t ci) const { return pageOf_[ci] != kNoPage; }

    bool remote(std::size_t ci) const {
        return !remote_.empty() && ((remote_[ci >> 6] >> (ci & 63u)) & 1u) != 0u;
    }
    void set_remote(std::size_t ci, bool on) {
        if (remote_.empty()) {
            if (!on) return;
            remote_.assign(kMacroCells / 64, 0u);
        }
        const std::uint64_t bit = std::uint64_t{1} << (ci & 63u);
        if (on) remote_[ci >> 6] |= bit;
        else remote_[ci >> 6] &= ~bit;
    }
    const std::vector<std::uint64_t>& remote_bits() const { return remote_; }
    void clear_remote() {
        remote_.clear();
        remote_.shrink_to_fit();
    }

    // Value of one sub-voxel. `base` is the cell's uniform value, supplied by
    // the caller (see header note); it is returned verbatim for unpaged cells.
    T at(std::size_t ci, int bit, T base) const {
        const std::uint32_t p = pageOf_[ci];
        return p == kNoPage ? base : pages_[p].v[bit];
    }

    // Toroidal convenience mirroring Field<T>::at.
    T at(int cx, int cy, int cz, int sx, int sy, int sz, T base) const {
        return at(macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz)),
                  sub_bit(sx, sy, sz), base);
    }

    // Direct page access for bulk work; nullptr when the cell is uniform.
    T* page(std::size_t ci) {
        const std::uint32_t p = pageOf_[ci];
        return p == kNoPage ? nullptr : pages_[p].v;
    }
    const T* page(std::size_t ci) const {
        const std::uint32_t p = pageOf_[ci];
        return p == kNoPage ? nullptr : pages_[p].v;
    }

    const std::uint32_t* page_table() const { return pageOf_.data(); }
    const T* pages_data() const {
        return pages_.empty() ? nullptr : pages_.front().v;
    }
    std::size_t page_count() const { return pages_.size(); }

    T* ensure_page(std::size_t ci, T base) {
        std::uint32_t p = pageOf_[ci];
        if (p == kNoPage) {
            if (!free_.empty()) {
                p = free_.back();
                free_.pop_back();
            } else {
                p = static_cast<std::uint32_t>(pages_.size());
                pages_.emplace_back();
            }
            pageOf_[ci] = p;
            T* v = pages_[p].v;
            std::fill_n(v, kSubVoxels, base);
            return v;
        }
        return pages_[p].v;
    }

    // Return the cell to uniform, recycling its page slot.
    void drop_page(std::size_t ci) {
        const std::uint32_t p = pageOf_[ci];
        if (p == kNoPage) return;
        free_.push_back(p);
        pageOf_[ci] = kNoPage;
        set_remote(ci, false);
    }

    static bool is_page_uniform(const T* v) {
        const T first = v[0];
        if (!(v[kSubVoxels - 1] == first) || !(v[kSubVoxels / 2] == first))
            return false;
        if constexpr (sizeof(T) == 2 &&
                      std::has_unique_object_representations_v<T> &&
                      (kSubVoxels % 4) == 0) {
            std::uint16_t u16 = 0;
            std::memcpy(&u16, &first, sizeof(u16));
            const std::uint64_t pat =
                static_cast<std::uint64_t>(u16) * 0x0001000100010001ull;
            for (int i = 0; i < kSubVoxels; i += 4) {
                std::uint64_t w = 0;
                std::memcpy(&w, v + i, sizeof(w));
                if (w != pat) return false;
            }
            return true;
        } else if constexpr (sizeof(T) == 3 &&
                             std::has_unique_object_representations_v<T> &&
                             (kSubVoxels % 8) == 0) {
            std::uint8_t buf[24];
            for (int k = 0; k < 8; ++k) std::memcpy(buf + k * 3, &first, 3);
            std::uint64_t pat[3];
            std::memcpy(pat, buf, 24);
            for (int i = 0; i < kSubVoxels; i += 8) {
                std::uint64_t w[3];
                std::memcpy(w, v + i, 24);
                if (w[0] != pat[0] || w[1] != pat[1] || w[2] != pat[2])
                    return false;
            }
            return true;
        } else {
            for (int i = 1; i < kSubVoxels; ++i)
                if (!(v[i] == first)) return false;
            return true;
        }
    }

    bool collapse_if_uniform(std::size_t ci, T* uniform) {
        const std::uint32_t p = pageOf_[ci];
        // remote: атомы отстали от автомата — суд однородности по ним стёр бы его материю
        if (p == kNoPage || remote(ci)) return false;
        const T* v = pages_[p].v;
        if (!is_page_uniform(v)) return false;
        if (uniform) *uniform = v[0];
        drop_page(ci);
        return true;
    }

    void reserve_pages(std::size_t n) { pages_.reserve(n); }

    void compact() {
        if (free_.empty()) return;
        const std::size_t keep = pages_in_use();
        std::vector<std::uint32_t> holes;
        holes.reserve(free_.size());
        for (std::uint32_t f : free_)
            if (f < keep) holes.push_back(f);
        std::size_t next = 0;
        for (std::size_t ci = 0; ci < kMacroCells; ++ci) {
            const std::uint32_t p = pageOf_[ci];
            if (p == kNoPage || p < keep) continue;
            const std::uint32_t t = holes[next++];
            pages_[t] = pages_[p];
            pageOf_[ci] = static_cast<std::uint32_t>(t);
        }
        pages_.resize(keep);
        pages_.shrink_to_fit(); // вернуть хвост, не только скрыть его
        free_.clear();
        free_.shrink_to_fit();
    }

    void clear() {
        std::fill(pageOf_.begin(), pageOf_.end(), kNoPage);
        pages_.clear();
        pages_.shrink_to_fit();
        free_.clear();
        free_.shrink_to_fit();
        remote_.clear();
        remote_.shrink_to_fit();
    }

    std::size_t pages_in_use() const { return pages_.size() - free_.size(); }
    std::size_t bytes() const {
        return pageOf_.capacity() * sizeof(std::uint32_t) +
               pages_.capacity() * sizeof(Page) +
               free_.capacity() * sizeof(std::uint32_t) +
               remote_.capacity() * sizeof(std::uint64_t);
    }

private:
    void revive_empty() {
        pageOf_.assign(kMacroCells, kNoPage);
        clear();
    }

    struct Page {
        T v[kSubVoxels];
    };
    static_assert(sizeof(Page) == sizeof(T) * kSubVoxels,
                  "pages must stay tight: pages_data() exposes the pool as one "
                  "contiguous T array with slot stride kSubVoxels");
    std::vector<std::uint32_t> pageOf_;
    std::vector<Page> pages_;
    std::vector<std::uint32_t> free_;
    std::vector<std::uint64_t> remote_;
};

class SubFieldRegistry {
public:
    template <class T>
    SubField<T>& get_or_create(const std::string& name) {
        auto it = fields_.find(name);
        if (it != fields_.end())
            return *static_cast<SubField<T>*>(it->second->ptr);
        auto holder = std::make_unique<Holder>();
        auto* f = new SubField<T>();
        holder->ptr = f;
        holder->tag = type_tag<T>();
        holder->deleter = [](void* p) { delete static_cast<SubField<T>*>(p); };
        SubField<T>& ref = *f;
        fields_.emplace(name, std::move(holder));
        return ref;
    }

    template <class T>
    SubField<T>* find(const std::string& name) {
        auto it = fields_.find(name);
        if (it == fields_.end()) return nullptr;
        if (it->second->tag != type_tag<T>()) return nullptr;
        return static_cast<SubField<T>*>(it->second->ptr);
    }
    template <class T>
    const SubField<T>* find(const std::string& name) const {
        auto it = fields_.find(name);
        if (it == fields_.end()) return nullptr;
        if (it->second->tag != type_tag<T>()) return nullptr;
        return static_cast<const SubField<T>*>(it->second->ptr);
    }

    bool exists(const std::string& name) const {
        return fields_.count(name) != 0;
    }
    std::size_t count() const { return fields_.size(); }

private:
    struct Holder {
        void* ptr = nullptr;
        TypeTag tag = nullptr;
        void (*deleter)(void*) = nullptr;
        ~Holder() {
            if (ptr && deleter) deleter(ptr);
        }
    };
    std::unordered_map<std::string, std::unique_ptr<Holder>> fields_;
};

} // namespace giga
