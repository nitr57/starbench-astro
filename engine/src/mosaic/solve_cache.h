// SPDX-License-Identifier: GPL-3.0-or-later

// The latest joint solutions of the fields of a mosaic, kept for a while (the latest few), so that
// Apply to All Fields, which settles every field at once against the same images, solves once:
// the other steps wait for the solution and take it. The key is the parameters and the images
// themselves (the same objects, still alive), so a kept solution is the one a new solve would
// give. Match Fields (processes/field_match.cpp) and Reproject to Sky Grid with a refined
// placement (processes/sky_grid_reprojection.cpp) keep theirs here.

#pragma once

#include <starbench/image.h>
#include <starbench/sky_mosaic.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <future>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace starbench::detail {

template <typename Solution> class SolveCache {
  public:
    struct Found {
        std::shared_ptr<const Solution> match;
        /// Whether the report was given already by the step that solved it.
        bool reported = false;
    };

    Found get(const std::string& key, const std::vector<FieldImage>& fields,
              const std::function<Solution()>& compute) {
        std::shared_future<std::shared_ptr<const Solution>> waiting;
        std::promise<std::shared_ptr<const Solution>> promise;
        std::uint64_t mine = 0;
        {
            const std::lock_guard lock(mutex_);
            for (const Entry& entry : entries_) {
                if (entry.key == key && entry.alive.size() == fields.size() &&
                    std::equal(entry.alive.begin(), entry.alive.end(), fields.begin(),
                               [](const std::weak_ptr<const Image>& kept, const FieldImage& f) {
                                   return kept.lock() == f.image;
                               })) {
                    waiting = entry.result;
                    break;
                }
            }
            if (!waiting.valid()) {
                Entry entry;
                entry.number = ++count_;
                entry.key = key;
                for (const FieldImage& field : fields) {
                    entry.alive.push_back(field.image);
                }
                entry.result = promise.get_future().share();
                waiting = entry.result;
                mine = entry.number;
                entries_.push_front(std::move(entry));
                while (entries_.size() > kept_solutions) {
                    entries_.pop_back();
                }
            }
        }
        if (mine != 0) {
            try {
                promise.set_value(std::make_shared<const Solution>(compute()));
            } catch (...) {
                promise.set_exception(std::current_exception());
                forget(mine);
                throw;
            }
            return Found{waiting.get(), false};
        }
        try {
            return Found{waiting.get(), true};
        } catch (...) {
            // Another step's solve failed or was cancelled: this step solves for itself.
            return Found{std::make_shared<const Solution>(compute()), false};
        }
    }

  private:
    static constexpr std::size_t kept_solutions = 4;

    struct Entry {
        std::uint64_t number = 0;
        std::string key;
        std::vector<std::weak_ptr<const Image>> alive;
        std::shared_future<std::shared_ptr<const Solution>> result;
    };

    void forget(std::uint64_t number) {
        const std::lock_guard lock(mutex_);
        entries_.remove_if([number](const Entry& entry) { return entry.number == number; });
    }

    std::mutex mutex_;
    std::list<Entry> entries_;
    std::uint64_t count_ = 0;
};

} // namespace starbench::detail
