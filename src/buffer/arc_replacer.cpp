// :bustub-keep-private:
//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// arc_replacer.cpp
//
// Identification: src/buffer/arc_replacer.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include "buffer/arc_replacer.h"
#include <algorithm>
#include <iterator>
#include <optional>
#include "common/config.h"

namespace bustub {

ArcReplacer::ArcReplacer(size_t num_frames) : replacer_size_(num_frames) {}

auto ArcReplacer::TryEvictFrom(std::list<frame_id_t> &live_list, std::list<page_id_t> &ghost_list,
                               ArcStatus ghost_status) -> std::optional<frame_id_t> {
  // Scan oldest-to-newest, skipping pinned frames.
  for (auto rit = live_list.rbegin(); rit != live_list.rend(); ++rit) {
    frame_id_t fid = *rit;
    auto map_it = alive_map_.find(fid);
    if (map_it == alive_map_.end() || !map_it->second->evictable_) {
      continue;
    }

    auto status = map_it->second;
    live_list.erase(std::next(rit).base());
    alive_iters_.erase(fid);
    alive_map_.erase(map_it);
    curr_size_--;

    status->evictable_ = false;
    status->arc_status_ = ghost_status;
    // Defensive cleanup in case page_id already had a stale ghost entry.
    if (auto stale_it = ghost_map_.find(status->page_id_); stale_it != ghost_map_.end()) {
      auto &stale_list = stale_it->second->arc_status_ == ArcStatus::MRU_GHOST ? mru_ghost_ : mfu_ghost_;
      stale_list.erase(ghost_iters_[status->page_id_]);
      ghost_iters_.erase(status->page_id_);
      ghost_map_.erase(stale_it);
    }
    ghost_list.push_front(status->page_id_);
    ghost_map_[status->page_id_] = status;
    ghost_iters_[status->page_id_] = ghost_list.begin();
    return fid;
  }
  return std::nullopt;
}

auto ArcReplacer::Evict() -> std::optional<frame_id_t> {
  std::lock_guard<std::mutex> guard(latch_);
  if (curr_size_ == 0) {
    return std::nullopt;
  }

  // Prefer MRU when it has reached target size; fall back to the other list if all pinned.
  if (mru_.size() >= mru_target_size_) {
    if (auto fid = TryEvictFrom(mru_, mru_ghost_, ArcStatus::MRU_GHOST); fid.has_value()) {
      return fid;
    }
    return TryEvictFrom(mfu_, mfu_ghost_, ArcStatus::MFU_GHOST);
  }
  if (auto fid = TryEvictFrom(mfu_, mfu_ghost_, ArcStatus::MFU_GHOST); fid.has_value()) {
    return fid;
  }
  return TryEvictFrom(mru_, mru_ghost_, ArcStatus::MRU_GHOST);
}

void ArcReplacer::RecordAccess(frame_id_t frame_id, page_id_t page_id, [[maybe_unused]] AccessType access_type) {
  std::lock_guard<std::mutex> guard(latch_);
  if (replacer_size_ == 0) {
    return;
  }

  // Case 1: already alive in MRU or MFU.
  auto alive_it = alive_map_.find(frame_id);
  if (alive_it != alive_map_.end()) {
    auto &status = alive_it->second;
    auto list_it = alive_iters_[frame_id];
    if (status->arc_status_ == ArcStatus::MRU) {
      mru_.erase(list_it);
      mfu_.push_front(frame_id);
      alive_iters_[frame_id] = mfu_.begin();
      status->arc_status_ = ArcStatus::MFU;
    } else {
      mfu_.splice(mfu_.begin(), mfu_, list_it);
    }
    return;
  }

  // Case 2 & 3: ghost hit -> adapt target size p and promote to MFU.
  auto ghost_it = ghost_map_.find(page_id);
  if (ghost_it != ghost_map_.end()) {
    auto status = ghost_it->second;
    if (status->arc_status_ == ArcStatus::MRU_GHOST) {
      size_t delta = mru_ghost_.size() >= mfu_ghost_.size() ? 1 : mfu_ghost_.size() / mru_ghost_.size();
      mru_target_size_ = std::min(mru_target_size_ + delta, replacer_size_);
      mru_ghost_.erase(ghost_iters_[page_id]);
    } else {
      size_t delta = mfu_ghost_.size() >= mru_ghost_.size() ? 1 : mru_ghost_.size() / mfu_ghost_.size();
      mru_target_size_ = mru_target_size_ > delta ? mru_target_size_ - delta : 0;
      mfu_ghost_.erase(ghost_iters_[page_id]);
    }
    ghost_iters_.erase(page_id);
    ghost_map_.erase(ghost_it);

    mfu_.push_front(frame_id);
    alive_map_[frame_id] = std::make_shared<FrameStatus>(page_id, frame_id, false, ArcStatus::MFU);
    alive_iters_[frame_id] = mfu_.begin();
    return;
  }

  // Case 4: full miss (4a: L1 full, 4b: L1 < c and total >= 2c).
  size_t l1_size = mru_.size() + mru_ghost_.size();
  size_t total_size = l1_size + mfu_.size() + mfu_ghost_.size();
  if (l1_size >= replacer_size_) {
    if (!mru_ghost_.empty()) {
      page_id_t drop_pid = mru_ghost_.back();
      mru_ghost_.pop_back();
      ghost_map_.erase(drop_pid);
      ghost_iters_.erase(drop_pid);
    }
  } else if (l1_size < replacer_size_ && total_size >= 2 * replacer_size_) {
    if (!mfu_ghost_.empty()) {
      page_id_t drop_pid = mfu_ghost_.back();
      mfu_ghost_.pop_back();
      ghost_map_.erase(drop_pid);
      ghost_iters_.erase(drop_pid);
    }
  }

  mru_.push_front(frame_id);
  alive_map_[frame_id] = std::make_shared<FrameStatus>(page_id, frame_id, false, ArcStatus::MRU);
  alive_iters_[frame_id] = mru_.begin();
}

void ArcReplacer::SetEvictable(frame_id_t frame_id, bool set_evictable) {
  std::lock_guard<std::mutex> guard(latch_);
  BUSTUB_ENSURE(frame_id >= 0 && static_cast<size_t>(frame_id) <= replacer_size_, "invalid frame id");
  auto it = alive_map_.find(frame_id);
  if (it == alive_map_.end()) {
    return;
  }
  auto &status = it->second;
  if (status->evictable_ == set_evictable) {
    return;
  }
  status->evictable_ = set_evictable;
  if (set_evictable) {
    curr_size_++;
  } else {
    curr_size_--;
  }
}

void ArcReplacer::Remove(frame_id_t frame_id) {
  std::lock_guard<std::mutex> guard(latch_);
  auto it = alive_map_.find(frame_id);
  if (it == alive_map_.end()) {
    return;
  }
  auto &status = it->second;
  BUSTUB_ENSURE(status->evictable_, "cannot remove non-evictable frame");

  auto list_it = alive_iters_[frame_id];
  if (status->arc_status_ == ArcStatus::MRU) {
    mru_.erase(list_it);
  } else {
    mfu_.erase(list_it);
  }
  alive_iters_.erase(frame_id);
  alive_map_.erase(it);
  curr_size_--;
}

auto ArcReplacer::Size() -> size_t {
  std::lock_guard<std::mutex> guard(latch_);
  return curr_size_;
}

}  // namespace bustub
