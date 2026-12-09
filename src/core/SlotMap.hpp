#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

#include "renderloom/Handle.hpp"

namespace renderloom::detail {

// Thread-safe generational slot storage.
//
// Slots are addressed by a dense index and a generation counter guards against
// stale handles after a slot is released and reused. Values are owned through
// shared_ptr so a caller can keep using a resolved value outside the lock while
// another thread releases or reuses the slot.
template <typename T>
class SlotMap
{
public:
    struct SlotRef {
        JobHandle handle;
        std::shared_ptr<T> value;
    };

    SlotMap() = default;
    ~SlotMap() = default;

    SlotMap(const SlotMap&) = delete;
    SlotMap& operator=(const SlotMap&) = delete;

    // Allocates a slot and runs `init` under the internal lock. `init` receives
    // the assigned handle and must return a non-null value; the slot becomes
    // visible to lookups only after `init` returns.
    template <typename Init>
    SlotRef createWith(Init&& init)
    {
        std::lock_guard lock(mutex_);

        const bool reuse = !freeIndices_.empty();
        const std::uint32_t index = reuse
            ? freeIndices_.back()
            : static_cast<std::uint32_t>(entries_.size());
        const std::uint32_t generation =
            reuse ? nextGeneration(entries_[index].generation) : 1u;

        const JobHandle handle{index, generation};
        std::shared_ptr<T> value = std::forward<Init>(init)(handle);
        if (!value) {
            return SlotRef{};
        }

        if (reuse) {
            entries_[index].generation = generation;
            entries_[index].value = std::move(value);
            freeIndices_.pop_back();
        } else {
            entries_.push_back(Entry{generation, std::move(value)});
        }

        return SlotRef{handle, entries_[index].value};
    }

    template <typename... Args>
    SlotRef create(Args&&... args)
    {
        return createWith([&](JobHandle) {
            return std::make_shared<T>(std::forward<Args>(args)...);
        });
    }

    // Returns nullptr for invalid, released or stale handles.
    std::shared_ptr<T> lookup(JobHandle handle) const
    {
        if (!handle.valid()) {
            return nullptr;
        }

        std::lock_guard lock(mutex_);
        // 非法句柄
        if (handle.index >= entries_.size()) {
            return nullptr;
        }
        const Entry& entry = entries_[handle.index];
        // 句柄过时
        if (!entry.value || entry.generation != handle.generation) {
            return nullptr;
        }
        return entry.value;
    }

    // Releases the value and bumps the slot generation.
    // Idempotent for stale handles.
    bool release(JobHandle handle)
    {
        // Move the value out under the lock, then destroy it after unlocking so
        // a large request body or callback is not released while the map is
        // blocking other lookups.
        std::shared_ptr<T> dropped;
        {
            std::lock_guard lock(mutex_);
            if (!handle.valid() || handle.index >= entries_.size()) {
                return false;
            }

            Entry& entry = entries_[handle.index];
            // 句柄过时
            if (!entry.value || entry.generation != handle.generation) {
                return false;
            }

            // 丢弃对象
            dropped = std::move(entry.value);
            entry.generation = nextGeneration(entry.generation);
            freeIndices_.push_back(handle.index);
        }
        dropped.reset();
        return true;
    }

    // Handles of all live slots, in slot-index order.
    std::vector<JobHandle> aliveHandles() const
    {
        std::lock_guard lock(mutex_);
        std::vector<JobHandle> handles;
        handles.reserve(entries_.size() - freeIndices_.size());
        for (std::uint32_t index = 0; index < entries_.size(); ++index) {
            const Entry& entry = entries_[index];
            if (entry.value) {
                handles.push_back(JobHandle{index, entry.generation});
            }
        }
        return handles;
    }

    [[nodiscard]] std::size_t size() const
    {
        std::lock_guard lock(mutex_);
        return entries_.size() - freeIndices_.size();
    }

    [[nodiscard]] bool empty() const
    {
        std::lock_guard lock(mutex_);
        return entries_.size() == freeIndices_.size();
    }

private:
    struct Entry {
        std::uint32_t generation = 0;
        std::shared_ptr<T> value;
    };

    // 句柄迭代
    static std::uint32_t nextGeneration(std::uint32_t current) noexcept
    {
        const std::uint32_t next = current + 1;
        return next == 0 ? 1 : next;
    }

    mutable std::mutex mutex_;
    std::vector<Entry> entries_;
    std::vector<std::uint32_t> freeIndices_;
};

} // namespace renderloom::detail
