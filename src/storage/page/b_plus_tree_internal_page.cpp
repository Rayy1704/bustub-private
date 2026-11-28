//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// b_plus_tree_internal_page.cpp
//
// Identification: src/storage/page/b_plus_tree_internal_page.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include <iostream>
#include <sstream>

#include "common/exception.h"
#include "storage/page/b_plus_tree_internal_page.h"

namespace bustub {
/*****************************************************************************
 * HELPER METHODS AND UTILITIES
 *****************************************************************************/

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::Init(int max_size) {
  SetPageType(IndexPageType::INTERNAL_PAGE);
  SetSize(0);
  SetMaxSize(max_size);
}

INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_INTERNAL_PAGE_TYPE::KeyAt(int index) const -> KeyType { return key_array_[index]; }

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::SetKeyAt(int index, const KeyType &key) { key_array_[index] = key; }

INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_INTERNAL_PAGE_TYPE::ValueIndex(const ValueType &value) const -> int {
  int sz = GetSize();
  for (int i = 0; i < sz; i++) {
    if (page_id_array_[i] == value) {
      return i;
    }
  }
  return -1;
}

INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_INTERNAL_PAGE_TYPE::ValueAt(int index) const -> ValueType { return page_id_array_[index]; }

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::SetValueAt(int index, const ValueType &value) { page_id_array_[index] = value; }

INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_INTERNAL_PAGE_TYPE::ChildIndex(const KeyType &key, const KeyComparator &comparator) const -> int {
  // Binary search keys[1..size-1] for the first key > target; child slot is one before it.
  int lo = 1;
  int hi = GetSize();
  while (lo < hi) {
    int mid = lo + ((hi - lo) / 2);
    if (comparator(key_array_[mid], key) <= 0) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  return lo - 1;
}

INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_INTERNAL_PAGE_TYPE::Lookup(const KeyType &key, const KeyComparator &comparator) const -> ValueType {
  return page_id_array_[ChildIndex(key, comparator)];
}

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::PopulateNewRoot(const ValueType &old_value, const KeyType &new_key,
                                                     const ValueType &new_value) {
  page_id_array_[0] = old_value;
  key_array_[1] = new_key;
  page_id_array_[1] = new_value;
  SetSize(2);
}

INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_INTERNAL_PAGE_TYPE::InsertNodeAfter(const ValueType &old_value, const KeyType &new_key,
                                                     const ValueType &new_value) -> int {
  int idx = ValueIndex(old_value) + 1;
  InsertAt(idx, new_key, new_value);
  return GetSize();
}

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::InsertAt(int index, const KeyType &key, const ValueType &value) {
  int sz = GetSize();
  for (int i = sz; i > index; i--) {
    key_array_[i] = key_array_[i - 1];
    page_id_array_[i] = page_id_array_[i - 1];
  }
  key_array_[index] = key;
  page_id_array_[index] = value;
  ChangeSizeBy(1);
}

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::RemoveAt(int index) {
  int sz = GetSize();
  for (int i = index; i + 1 < sz; i++) {
    key_array_[i] = key_array_[i + 1];
    page_id_array_[i] = page_id_array_[i + 1];
  }
  ChangeSizeBy(-1);
}

INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_INTERNAL_PAGE_TYPE::SplitAndInsert(BPlusTreeInternalPage *recipient, const KeyType &new_key,
                                                    const ValueType &new_value, const KeyComparator &comparator)
    -> KeyType {
  int sz = GetSize();
  int ins_idx = ChildIndex(new_key, comparator) + 1;
  int total = sz + 1;
  int left_size = total / 2;
  int right_size = total - left_size;

  auto key_at = [&](int i) -> const KeyType & {
    if (i < ins_idx) {
      return key_array_[i];
    }
    if (i == ins_idx) {
      return new_key;
    }
    return key_array_[i - 1];
  };
  auto val_at = [&](int i) -> const ValueType & {
    if (i < ins_idx) {
      return page_id_array_[i];
    }
    if (i == ins_idx) {
      return new_value;
    }
    return page_id_array_[i - 1];
  };

  KeyType promoted_key = key_at(left_size);
  recipient->page_id_array_[0] = val_at(left_size);
  for (int i = 1; i < right_size; i++) {
    recipient->key_array_[i] = key_at(left_size + i);
    recipient->page_id_array_[i] = val_at(left_size + i);
  }
  recipient->SetSize(right_size);

  if (ins_idx < left_size) {
    for (int i = left_size - 1; i > ins_idx; i--) {
      key_array_[i] = key_array_[i - 1];
      page_id_array_[i] = page_id_array_[i - 1];
    }
    key_array_[ins_idx] = new_key;
    page_id_array_[ins_idx] = new_value;
  }
  SetSize(left_size);
  return promoted_key;
}

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::MoveAllTo(BPlusTreeInternalPage *recipient, const KeyType &middle_key) {
  int rsz = recipient->GetSize();
  int sz = GetSize();
  recipient->key_array_[rsz] = middle_key;
  recipient->page_id_array_[rsz] = page_id_array_[0];
  for (int i = 1; i < sz; i++) {
    recipient->key_array_[rsz + i] = key_array_[i];
    recipient->page_id_array_[rsz + i] = page_id_array_[i];
  }
  recipient->ChangeSizeBy(sz);
  SetSize(0);
}

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::MoveFirstToEndOf(BPlusTreeInternalPage *recipient, const KeyType &middle_key) {
  int rsz = recipient->GetSize();
  recipient->key_array_[rsz] = middle_key;
  recipient->page_id_array_[rsz] = page_id_array_[0];
  recipient->ChangeSizeBy(1);

  int sz = GetSize();
  for (int i = 0; i + 1 < sz; i++) {
    page_id_array_[i] = page_id_array_[i + 1];
    if (i > 0) {
      key_array_[i] = key_array_[i + 1];
    }
  }
  ChangeSizeBy(-1);
}

INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_INTERNAL_PAGE_TYPE::MoveLastToFrontOf(BPlusTreeInternalPage *recipient, const KeyType &middle_key) {
  int rsz = recipient->GetSize();
  for (int i = rsz; i > 1; i--) {
    recipient->key_array_[i] = recipient->key_array_[i - 1];
    recipient->page_id_array_[i] = recipient->page_id_array_[i - 1];
  }
  recipient->key_array_[1] = middle_key;
  recipient->page_id_array_[1] = recipient->page_id_array_[0];
  recipient->page_id_array_[0] = page_id_array_[GetSize() - 1];
  recipient->ChangeSizeBy(1);
  ChangeSizeBy(-1);
}

// valuetype for internalNode should be page id_t
template class BPlusTreeInternalPage<GenericKey<4>, page_id_t, GenericComparator<4>>;
template class BPlusTreeInternalPage<GenericKey<8>, page_id_t, GenericComparator<8>>;
template class BPlusTreeInternalPage<GenericKey<16>, page_id_t, GenericComparator<16>>;
template class BPlusTreeInternalPage<GenericKey<32>, page_id_t, GenericComparator<32>>;
template class BPlusTreeInternalPage<GenericKey<64>, page_id_t, GenericComparator<64>>;
}  // namespace bustub
