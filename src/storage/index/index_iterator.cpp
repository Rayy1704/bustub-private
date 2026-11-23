//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// index_iterator.cpp
//
// Identification: src/storage/index/index_iterator.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

/**
 * index_iterator.cpp
 */
#include <cassert>

#include "storage/index/index_iterator.h"

namespace bustub {

/**
 * @note you can change the destructor/constructor method here
 * set your own input parameters
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
INDEXITERATOR_TYPE::IndexIterator() = default;

FULL_INDEX_TEMPLATE_ARGUMENTS
INDEXITERATOR_TYPE::IndexIterator(std::shared_ptr<TracedBufferPoolManager> bpm, ReadPageGuard guard, int index)
    : bpm_(std::move(bpm)), guard_(std::move(guard)), page_id_(guard_->GetPageId()), index_(index) {
  AdvanceToValid();
}

FULL_INDEX_TEMPLATE_ARGUMENTS
INDEXITERATOR_TYPE::~IndexIterator() = default;  // NOLINT

FULL_INDEX_TEMPLATE_ARGUMENTS
void INDEXITERATOR_TYPE::AdvanceToValid() {
  while (guard_.has_value()) {
    auto *leaf = guard_->template As<B_PLUS_TREE_LEAF_PAGE_TYPE>();
    int sz = leaf->GetSize();
    while (index_ < sz && leaf->IsTombstoned(index_)) {
      index_++;
    }
    if (index_ < sz) {
      return;
    }

    page_id_t next_pid = leaf->GetNextPageId();
    if (next_pid == INVALID_PAGE_ID) {
      guard_ = std::nullopt;
      page_id_ = INVALID_PAGE_ID;
      index_ = 0;
      return;
    }

    auto next_guard = bpm_->ReadPage(next_pid);
    guard_ = std::move(next_guard);
    page_id_ = next_pid;
    index_ = 0;
  }
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::IsEnd() -> bool { return !guard_.has_value(); }

FULL_INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::operator*() -> std::pair<const KeyType &, const ValueType &> {
  BUSTUB_ASSERT(guard_.has_value(), "cannot dereference end iterator");
  auto *leaf = guard_->template As<B_PLUS_TREE_LEAF_PAGE_TYPE>();
  return {leaf->KeyRefAt(index_), leaf->ValueRefAt(index_)};
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto INDEXITERATOR_TYPE::operator++() -> INDEXITERATOR_TYPE & {
  if (!guard_.has_value()) {
    return *this;
  }
  index_++;
  AdvanceToValid();
  return *this;
}

template class IndexIterator<GenericKey<4>, RID, GenericComparator<4>>;

template class IndexIterator<GenericKey<8>, RID, GenericComparator<8>>;
template class IndexIterator<GenericKey<8>, RID, GenericComparator<8>, 3>;
template class IndexIterator<GenericKey<8>, RID, GenericComparator<8>, 2>;
template class IndexIterator<GenericKey<8>, RID, GenericComparator<8>, 1>;
template class IndexIterator<GenericKey<8>, RID, GenericComparator<8>, -1>;

template class IndexIterator<GenericKey<16>, RID, GenericComparator<16>>;

template class IndexIterator<GenericKey<32>, RID, GenericComparator<32>>;

template class IndexIterator<GenericKey<64>, RID, GenericComparator<64>>;

}  // namespace bustub
