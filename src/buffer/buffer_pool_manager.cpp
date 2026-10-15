//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// buffer_pool_manager.cpp
//
// Identification: src/buffer/buffer_pool_manager.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include "buffer/buffer_pool_manager.h"
#include "buffer/arc_replacer.h"
#include "common/config.h"
#include "common/macros.h"

namespace bustub {

/**
 * @brief The constructor for a `FrameHeader` that initializes all fields to default values.
 *
 * See the documentation for `FrameHeader` in "buffer/buffer_pool_manager.h" for more information.
 *
 * @param frame_id The frame ID / index of the frame we are creating a header for.
 */
FrameHeader::FrameHeader(frame_id_t frame_id) : frame_id_(frame_id), data_(BUSTUB_PAGE_SIZE, 0) { Reset(); }

/**
 * @brief Get a raw const pointer to the frame's data.
 *
 * @return const char* A pointer to immutable data that the frame stores.
 */
auto FrameHeader::GetData() const -> const char * { return data_.data(); }

/**
 * @brief Get a raw mutable pointer to the frame's data.
 *
 * @return char* A pointer to mutable data that the frame stores.
 */
auto FrameHeader::GetDataMut() -> char * { return data_.data(); }

/**
 * @brief Resets a `FrameHeader`'s member fields.
 */
void FrameHeader::Reset() {
  std::fill(data_.begin(), data_.end(), 0);
  pin_count_.store(0);
  is_dirty_ = false;
  page_id_ = std::nullopt;
}

/**
 * @brief Creates a new `BufferPoolManager` instance and initializes all fields.
 *
 * See the documentation for `BufferPoolManager` in "buffer/buffer_pool_manager.h" for more information.
 *
 * ### Implementation
 *
 * We have implemented the constructor for you in a way that makes sense with our reference solution. You are free to
 * change anything you would like here if it doesn't fit with you implementation.
 *
 * Be warned, though! If you stray too far away from our guidance, it will be much harder for us to help you. Our
 * recommendation would be to first implement the buffer pool manager using the stepping stones we have provided.
 *
 * Once you have a fully working solution (all Gradescope test cases pass), then you can try more interesting things!
 *
 * @param num_frames The size of the buffer pool.
 * @param disk_manager The disk manager.
 * @param log_manager The log manager. Please ignore this for P1.
 */
BufferPoolManager::BufferPoolManager(size_t num_frames, DiskManager *disk_manager, LogManager *log_manager)
    : num_frames_(num_frames),
      next_page_id_(0),
      bpm_latch_(std::make_shared<std::mutex>()),
      replacer_(std::make_shared<ArcReplacer>(num_frames)),
      disk_scheduler_(std::make_shared<DiskScheduler>(disk_manager)),
      log_manager_(log_manager) {
  // Not strictly necessary...
  std::scoped_lock latch(*bpm_latch_);

  // Initialize the monotonically increasing counter at 0.
  next_page_id_.store(0);

  // Allocate all of the in-memory frames up front.
  frames_.reserve(num_frames_);

  // The page table should have exactly `num_frames_` slots, corresponding to exactly `num_frames_` frames.
  page_table_.reserve(num_frames_);

  // Initialize all of the frame headers, and fill the free frame list with all possible frame IDs (since all frames are
  // initially free).
  for (size_t i = 0; i < num_frames_; i++) {
    frames_.push_back(std::make_shared<FrameHeader>(i));
    free_frames_.push_back(static_cast<int>(i));
  }
}

/**
 * @brief Destroys the `BufferPoolManager`, freeing up all memory that the buffer pool was using.
 */
BufferPoolManager::~BufferPoolManager() = default;

/**
 * @brief Returns the number of frames that this buffer pool manages.
 */
auto BufferPoolManager::Size() const -> size_t { return num_frames_; }

auto BufferPoolManager::NewPage() -> page_id_t { return next_page_id_.fetch_add(1); }

auto BufferPoolManager::DeletePage(page_id_t page_id) -> bool {
  std::scoped_lock<std::mutex> guard(*bpm_latch_);

  auto it = page_table_.find(page_id);
  if (it != page_table_.end()) {
    frame_id_t fid = it->second;
    auto &frame = frames_[fid];
    if (frame->pin_count_.load() > 0) {
      return false;
    }

    replacer_->Remove(fid);
    page_table_.erase(it);
    frame->Reset();
    free_frames_.push_back(fid);
  }

  disk_scheduler_->DeallocatePage(page_id);
  return true;
}

void BufferPoolManager::WriteBackFrame(page_id_t page_id, FrameHeader *frame) {
  auto promise = disk_scheduler_->CreatePromise();
  auto fut = promise.get_future();
  std::vector<DiskRequest> reqs;
  reqs.push_back(DiskRequest{/*is_write_=*/true, frame->data_.data(), page_id, std::move(promise)});
  disk_scheduler_->Schedule(reqs);
  fut.get();
}

auto BufferPoolManager::GrabFrameForPage(page_id_t page_id, AccessType access_type) -> std::shared_ptr<FrameHeader> {
  if (page_id == INVALID_PAGE_ID) {
    return nullptr;
  }

  std::unique_lock<std::mutex> bpm_lock(*bpm_latch_);

  // Resident hit: bump pin count and mark non-evictable before dropping bpm_latch_.
  if (auto it = page_table_.find(page_id); it != page_table_.end()) {
    frame_id_t fid = it->second;
    auto frame = frames_[fid];
    frame->pin_count_.fetch_add(1);
    replacer_->RecordAccess(fid, page_id, access_type);
    replacer_->SetEvictable(fid, false);
    return frame;
  }

  frame_id_t fid = INVALID_FRAME_ID;
  bool evicted = false;
  if (!free_frames_.empty()) {
    fid = free_frames_.front();
    free_frames_.pop_front();
  } else {
    auto victim = replacer_->Evict();
    if (!victim.has_value()) {
      return nullptr;
    }
    fid = victim.value();
    evicted = true;
  }

  auto frame = frames_[fid];
  std::vector<DiskRequest> io_reqs;
  std::future<bool> write_fut;
  bool need_write = false;

  if (evicted && frame->page_id_.has_value()) {
    page_id_t old_pid = frame->page_id_.value();
    if (frame->is_dirty_) {
      auto write_promise = disk_scheduler_->CreatePromise();
      write_fut = write_promise.get_future();
      io_reqs.push_back(DiskRequest{/*is_write_=*/true, frame->data_.data(), old_pid, std::move(write_promise)});
      need_write = true;
    }
    page_table_.erase(old_pid);
  }

  // Acquire exclusive frame latch before releasing bpm_latch_ so waiters block until disk read completes.
  frame->rwlatch_.lock();

  frame->page_id_ = page_id;
  frame->is_dirty_ = false;
  frame->pin_count_.store(1);
  page_table_[page_id] = fid;
  replacer_->RecordAccess(fid, page_id, access_type);
  replacer_->SetEvictable(fid, false);

  // Enqueue both writeback (if any) and read before releasing bpm_latch_ so FIFO order prevents stale reads.
  auto read_promise = disk_scheduler_->CreatePromise();
  auto read_fut = read_promise.get_future();
  io_reqs.push_back(DiskRequest{/*is_write_=*/false, frame->data_.data(), page_id, std::move(read_promise)});
  disk_scheduler_->Schedule(io_reqs);

  bpm_lock.unlock();

  if (need_write) {
    write_fut.get();
  }
  read_fut.get();

  frame->rwlatch_.unlock();
  return frame;
}

auto BufferPoolManager::CheckedWritePage(page_id_t page_id, AccessType access_type) -> std::optional<WritePageGuard> {
  auto frame = GrabFrameForPage(page_id, access_type);
  if (frame == nullptr) {
    return std::nullopt;
  }
  return WritePageGuard(page_id, std::move(frame), replacer_, bpm_latch_, disk_scheduler_);
}

auto BufferPoolManager::CheckedReadPage(page_id_t page_id, AccessType access_type) -> std::optional<ReadPageGuard> {
  auto frame = GrabFrameForPage(page_id, access_type);
  if (frame == nullptr) {
    return std::nullopt;
  }
  return ReadPageGuard(page_id, std::move(frame), replacer_, bpm_latch_, disk_scheduler_);
}

/**
 * @brief A wrapper around `CheckedWritePage` that unwraps the inner value if it exists.
 *
 * If `CheckedWritePage` returns a `std::nullopt`, **this function aborts the entire process.**
 *
 * This function should **only** be used for testing and ergonomic's sake. If it is at all possible that the buffer pool
 * manager might run out of memory, then use `CheckedPageWrite` to allow you to handle that case.
 *
 * See the documentation for `CheckedPageWrite` for more information about implementation.
 *
 * @param page_id The ID of the page we want to read.
 * @param access_type The type of page access.
 * @return WritePageGuard A page guard ensuring exclusive and mutable access to a page's data.
 */
auto BufferPoolManager::WritePage(page_id_t page_id, AccessType access_type) -> WritePageGuard {
  auto guard_opt = CheckedWritePage(page_id, access_type);

  if (!guard_opt.has_value()) {
    fmt::println(stderr, "\n`CheckedWritePage` failed to bring in page {}\n", page_id);
    std::abort();
  }

  return std::move(guard_opt).value();
}

/**
 * @brief A wrapper around `CheckedReadPage` that unwraps the inner value if it exists.
 *
 * If `CheckedReadPage` returns a `std::nullopt`, **this function aborts the entire process.**
 *
 * This function should **only** be used for testing and ergonomic's sake. If it is at all possible that the buffer pool
 * manager might run out of memory, then use `CheckedPageWrite` to allow you to handle that case.
 *
 * See the documentation for `CheckedPageRead` for more information about implementation.
 *
 * @param page_id The ID of the page we want to read.
 * @param access_type The type of page access.
 * @return ReadPageGuard A page guard ensuring shared and read-only access to a page's data.
 */
auto BufferPoolManager::ReadPage(page_id_t page_id, AccessType access_type) -> ReadPageGuard {
  auto guard_opt = CheckedReadPage(page_id, access_type);

  if (!guard_opt.has_value()) {
    fmt::println(stderr, "\n`CheckedReadPage` failed to bring in page {}\n", page_id);
    std::abort();
  }

  return std::move(guard_opt).value();
}

auto BufferPoolManager::FlushPageUnsafe(page_id_t page_id) -> bool {
  std::unique_lock<std::mutex> bpm_lock(*bpm_latch_);
  auto it = page_table_.find(page_id);
  if (it == page_table_.end()) {
    return false;
  }

  auto frame = frames_[it->second];
  // Clear dirty bit before I/O so concurrent writes aren't lost.
  bool should_write = frame->is_dirty_;
  frame->is_dirty_ = false;
  bpm_lock.unlock();

  if (should_write) {
    WriteBackFrame(page_id, frame.get());
  }
  return true;
}

auto BufferPoolManager::FlushPage(page_id_t page_id) -> bool {
  std::unique_lock<std::mutex> bpm_lock(*bpm_latch_);
  auto it = page_table_.find(page_id);
  if (it == page_table_.end()) {
    return false;
  }

  frame_id_t fid = it->second;
  auto frame = frames_[fid];
  frame->pin_count_.fetch_add(1);
  replacer_->SetEvictable(fid, false);
  bpm_lock.unlock();

  {
    std::unique_lock<std::shared_mutex> page_lock(frame->rwlatch_);
    if (frame->is_dirty_) {
      WriteBackFrame(page_id, frame.get());
      frame->is_dirty_ = false;
    }
  }

  bpm_lock.lock();
  if (frame->pin_count_.fetch_sub(1) == 1) {
    replacer_->SetEvictable(fid, true);
  }
  return true;
}

void BufferPoolManager::FlushAllPagesUnsafe() {
  std::vector<std::pair<page_id_t, std::shared_ptr<FrameHeader>>> entries;
  {
    std::scoped_lock<std::mutex> guard(*bpm_latch_);
    entries.reserve(page_table_.size());
    for (const auto &[pid, fid] : page_table_) {
      entries.emplace_back(pid, frames_[fid]);
    }
  }

  for (auto &[pid, frame] : entries) {
    if (!frame->is_dirty_) {
      continue;
    }
    frame->is_dirty_ = false;
    WriteBackFrame(pid, frame.get());
  }
}

void BufferPoolManager::FlushAllPages() {
  std::vector<page_id_t> page_ids;
  {
    std::scoped_lock<std::mutex> guard(*bpm_latch_);
    page_ids.reserve(page_table_.size());
    for (const auto &[pid, fid] : page_table_) {
      page_ids.push_back(pid);
    }
  }

  for (page_id_t pid : page_ids) {
    FlushPage(pid);
  }
}

auto BufferPoolManager::GetPinCount(page_id_t page_id) -> std::optional<size_t> {
  std::scoped_lock<std::mutex> guard(*bpm_latch_);
  auto it = page_table_.find(page_id);
  if (it == page_table_.end()) {
    return std::nullopt;
  }
  return frames_[it->second]->pin_count_.load();
}

}  // namespace bustub
