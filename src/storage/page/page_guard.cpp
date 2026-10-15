//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// page_guard.cpp
//
// Identification: src/storage/page/page_guard.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include "storage/page/page_guard.h"
#include <memory>
#include <utility>
#include <vector>
#include "buffer/arc_replacer.h"
#include "common/macros.h"

namespace bustub {

ReadPageGuard::ReadPageGuard(page_id_t page_id, std::shared_ptr<FrameHeader> frame,
                             std::shared_ptr<ArcReplacer> replacer, std::shared_ptr<std::mutex> bpm_latch,
                             std::shared_ptr<DiskScheduler> disk_scheduler)
    : page_id_(page_id),
      frame_(std::move(frame)),
      replacer_(std::move(replacer)),
      bpm_latch_(std::move(bpm_latch)),
      disk_scheduler_(std::move(disk_scheduler)) {
  read_lock_ = std::shared_lock<std::shared_mutex>(frame_->rwlatch_);
  is_valid_ = true;
}

ReadPageGuard::ReadPageGuard(ReadPageGuard &&that) noexcept
    : page_id_(that.page_id_),
      frame_(std::move(that.frame_)),
      replacer_(std::move(that.replacer_)),
      bpm_latch_(std::move(that.bpm_latch_)),
      disk_scheduler_(std::move(that.disk_scheduler_)),
      is_valid_(that.is_valid_),
      read_lock_(std::move(that.read_lock_)) {
  that.is_valid_ = false;
  that.page_id_ = INVALID_PAGE_ID;
}

auto ReadPageGuard::operator=(ReadPageGuard &&that) noexcept -> ReadPageGuard & {
  if (this == &that) {
    return *this;
  }
  Drop();
  page_id_ = that.page_id_;
  frame_ = std::move(that.frame_);
  replacer_ = std::move(that.replacer_);
  bpm_latch_ = std::move(that.bpm_latch_);
  disk_scheduler_ = std::move(that.disk_scheduler_);
  is_valid_ = that.is_valid_;
  read_lock_ = std::move(that.read_lock_);
  that.is_valid_ = false;
  that.page_id_ = INVALID_PAGE_ID;
  return *this;
}

auto ReadPageGuard::GetPageId() const -> page_id_t {
  BUSTUB_ENSURE(is_valid_, "tried to use an invalid read guard");
  return page_id_;
}

auto ReadPageGuard::GetData() const -> const char * {
  BUSTUB_ENSURE(is_valid_, "tried to use an invalid read guard");
  return frame_->GetData();
}

auto ReadPageGuard::IsDirty() const -> bool {
  BUSTUB_ENSURE(is_valid_, "tried to use an invalid read guard");
  return frame_->is_dirty_;
}

void ReadPageGuard::Flush() {
  if (!is_valid_ || !frame_->is_dirty_) {
    return;
  }
  auto promise = disk_scheduler_->CreatePromise();
  auto done = promise.get_future();
  std::vector<DiskRequest> batch;
  batch.push_back(DiskRequest{/*is_write_=*/true, frame_->data_.data(), page_id_, std::move(promise)});
  disk_scheduler_->Schedule(batch);
  done.get();
  frame_->is_dirty_ = false;
}

void ReadPageGuard::Drop() {
  if (!is_valid_) {
    return;
  }
  is_valid_ = false;

  // Release frame latch before taking bpm_latch_ to keep lock order acyclic.
  if (read_lock_.owns_lock()) {
    read_lock_.unlock();
  }

  {
    std::scoped_lock<std::mutex> guard(*bpm_latch_);
    if (frame_->pin_count_.fetch_sub(1) == 1) {
      replacer_->SetEvictable(frame_->frame_id_, true);
    }
  }

  frame_.reset();
  replacer_.reset();
  bpm_latch_.reset();
  disk_scheduler_.reset();
}

ReadPageGuard::~ReadPageGuard() { Drop(); }

WritePageGuard::WritePageGuard(page_id_t page_id, std::shared_ptr<FrameHeader> frame,
                               std::shared_ptr<ArcReplacer> replacer, std::shared_ptr<std::mutex> bpm_latch,
                               std::shared_ptr<DiskScheduler> disk_scheduler)
    : page_id_(page_id),
      frame_(std::move(frame)),
      replacer_(std::move(replacer)),
      bpm_latch_(std::move(bpm_latch)),
      disk_scheduler_(std::move(disk_scheduler)) {
  frame_->rwlatch_.lock();
  frame_->is_dirty_ = true;
  is_valid_ = true;
}

WritePageGuard::WritePageGuard(WritePageGuard &&that) noexcept {
  if (that.is_valid_) {
    page_id_ = that.page_id_;
    frame_ = std::move(that.frame_);
    replacer_ = std::move(that.replacer_);
    bpm_latch_ = std::move(that.bpm_latch_);
    disk_scheduler_ = std::move(that.disk_scheduler_);
    is_valid_ = true;
    that.is_valid_ = false;
    that.page_id_ = INVALID_PAGE_ID;
  }
}

auto WritePageGuard::operator=(WritePageGuard &&that) noexcept -> WritePageGuard & {
  if (this != &that) {
    Drop();
    if (that.is_valid_) {
      page_id_ = that.page_id_;
      frame_ = std::move(that.frame_);
      replacer_ = std::move(that.replacer_);
      bpm_latch_ = std::move(that.bpm_latch_);
      disk_scheduler_ = std::move(that.disk_scheduler_);
      is_valid_ = true;
      that.is_valid_ = false;
      that.page_id_ = INVALID_PAGE_ID;
    }
  }
  return *this;
}

auto WritePageGuard::GetPageId() const -> page_id_t {
  BUSTUB_ENSURE(is_valid_, "tried to use an invalid write guard");
  return page_id_;
}

auto WritePageGuard::GetData() const -> const char * {
  BUSTUB_ENSURE(is_valid_, "tried to use an invalid write guard");
  return frame_->GetData();
}

auto WritePageGuard::GetDataMut() -> char * {
  BUSTUB_ENSURE(is_valid_, "tried to use an invalid write guard");
  frame_->is_dirty_ = true;
  return frame_->GetDataMut();
}

auto WritePageGuard::IsDirty() const -> bool {
  BUSTUB_ENSURE(is_valid_, "tried to use an invalid write guard");
  return frame_->is_dirty_;
}

void WritePageGuard::Flush() {
  if (!is_valid_) {
    return;
  }
  if (frame_->is_dirty_) {
    auto p = disk_scheduler_->CreatePromise();
    auto f = p.get_future();
    std::vector<DiskRequest> reqs;
    reqs.push_back(DiskRequest{/*is_write_=*/true, frame_->data_.data(), page_id_, std::move(p)});
    disk_scheduler_->Schedule(reqs);
    f.get();
    frame_->is_dirty_ = false;
  }
}

void WritePageGuard::Drop() {
  if (!is_valid_) {
    return;
  }
  is_valid_ = false;

  frame_->rwlatch_.unlock();

  std::unique_lock<std::mutex> bpm_lk(*bpm_latch_);
  if (frame_->pin_count_.fetch_sub(1) == 1) {
    replacer_->SetEvictable(frame_->frame_id_, true);
  }
  bpm_lk.unlock();

  frame_.reset();
  replacer_.reset();
  bpm_latch_.reset();
  disk_scheduler_.reset();
}

WritePageGuard::~WritePageGuard() { Drop(); }

}  // namespace bustub
