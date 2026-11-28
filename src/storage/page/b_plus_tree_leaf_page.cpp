//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// b_plus_tree_leaf_page.cpp
//
// Identification: src/storage/page/b_plus_tree_leaf_page.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include <algorithm>
#include <sstream>

#include "common/exception.h"
#include "common/rid.h"
#include "storage/page/b_plus_tree_leaf_page.h"

namespace bustub {

/*****************************************************************************
 * HELPER METHODS AND UTILITIES
 *****************************************************************************/

FULL_INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::Init(int max_size) {
  SetPageType(IndexPageType::LEAF_PAGE);
  SetSize(0);
  SetMaxSize(max_size);
  next_page_id_ = INVALID_PAGE_ID;
  num_tombstones_ = 0;
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::GetTombstones() const -> std::vector<KeyType> {
  std::vector<KeyType> res;
  if constexpr (LEAF_PAGE_TOMB_CNT > 0) {
    res.reserve(num_tombstones_);
    for (size_t i = 0; i < num_tombstones_; i++) {
      res.push_back(key_array_[tombstones_[i]]);
    }
  }
  return res;
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::GetNextPageId() const -> page_id_t { return next_page_id_; }

FULL_INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::SetNextPageId(page_id_t next_page_id) { next_page_id_ = next_page_id; }

FULL_INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::KeyAt(int index) const -> KeyType { return key_array_[index]; }

FULL_INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::ValueAt(int index) const -> ValueType { return rid_array_[index]; }

FULL_INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::KeyRefAt(int index) const -> const KeyType & { return key_array_[index]; }

FULL_INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::ValueRefAt(int index) const -> const ValueType & { return rid_array_[index]; }

FULL_INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::GetTombstoneCount() const -> size_t { return num_tombstones_; }

FULL_INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::IsTombstoned(int index) const -> bool {
  if constexpr (LEAF_PAGE_TOMB_CNT > 0) {
    auto target = static_cast<size_t>(index);
    for (size_t i = 0; i < num_tombstones_; i++) {
      if (tombstones_[i] == target) {
        return true;
      }
    }
  }
  return false;
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::RemoveTombstone(size_t index) -> bool {
  if constexpr (LEAF_PAGE_TOMB_CNT > 0) {
    size_t count = std::min<size_t>(num_tombstones_, LEAF_PAGE_TOMB_CNT);
    for (size_t i = 0; i < count; i++) {
      if (tombstones_[i] == index) {
        for (size_t j = i + 1; j < count; j++) {
          tombstones_[j - 1] = tombstones_[j];
        }
        num_tombstones_ = count - 1;
        return true;
      }
    }
  }
  return false;
}

FULL_INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::ErasePhysical(int index) {
  int sz = GetSize();
  for (int i = index; i + 1 < sz; i++) {
    key_array_[i] = key_array_[i + 1];
    rid_array_[i] = rid_array_[i + 1];
  }
  ChangeSizeBy(-1);

  if constexpr (LEAF_PAGE_TOMB_CNT > 0) {
    auto cut = static_cast<size_t>(index);
    for (size_t i = 0; i < num_tombstones_; i++) {
      if (tombstones_[i] > cut) {
        tombstones_[i]--;
      }
    }
  }
}

FULL_INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::AppendTombstone(size_t index) {
  if constexpr (LEAF_PAGE_TOMB_CNT > 0) {
    if (num_tombstones_ >= LEAF_PAGE_TOMB_CNT) {
      size_t victim = tombstones_[0];
      for (size_t i = 1; i < LEAF_PAGE_TOMB_CNT; i++) {
        tombstones_[i - 1] = tombstones_[i];
      }
      num_tombstones_ = LEAF_PAGE_TOMB_CNT - 1;
      ErasePhysical(static_cast<int>(victim));
      if (index > victim) {
        index--;
      }
    }
    if (num_tombstones_ < LEAF_PAGE_TOMB_CNT) {
      tombstones_[num_tombstones_++] = index;
    }
  }
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::KeyIndex(const KeyType &key, const KeyComparator &comparator) const -> int {
  int lo = 0;
  int hi = GetSize();
  while (lo < hi) {
    int mid = lo + ((hi - lo) / 2);
    if (comparator(key_array_[mid], key) < 0) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  return lo;
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::Lookup(const KeyType &key, ValueType *value, const KeyComparator &comparator) const
    -> bool {
  int idx = KeyIndex(key, comparator);
  if (idx < GetSize() && comparator(key_array_[idx], key) == 0 && !IsTombstoned(idx)) {
    *value = rid_array_[idx];
    return true;
  }
  return false;
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::Insert(const KeyType &key, const ValueType &value, const KeyComparator &comparator)
    -> bool {
  int idx = KeyIndex(key, comparator);
  int sz = GetSize();
  if (idx < sz && comparator(key_array_[idx], key) == 0) {
    // Resurrect tombstoned entry in place; reject live duplicate.
    if (RemoveTombstone(static_cast<size_t>(idx))) {
      rid_array_[idx] = value;
      return true;
    }
    return false;
  }

  for (int i = sz; i > idx; i--) {
    key_array_[i] = key_array_[i - 1];
    rid_array_[i] = rid_array_[i - 1];
  }
  key_array_[idx] = key;
  rid_array_[idx] = value;
  ChangeSizeBy(1);

  if constexpr (LEAF_PAGE_TOMB_CNT > 0) {
    auto pos = static_cast<size_t>(idx);
    for (size_t i = 0; i < num_tombstones_; i++) {
      if (tombstones_[i] >= pos) {
        tombstones_[i]++;
      }
    }
  }
  return true;
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto B_PLUS_TREE_LEAF_PAGE_TYPE::Remove(const KeyType &key, const KeyComparator &comparator) -> bool {
  int idx = KeyIndex(key, comparator);
  if (idx >= GetSize() || comparator(key_array_[idx], key) != 0 || IsTombstoned(idx)) {
    return false;
  }

  if constexpr (LEAF_PAGE_TOMB_CNT == 0) {
    ErasePhysical(idx);
  } else {
    AppendTombstone(static_cast<size_t>(idx));
  }
  return true;
}

FULL_INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::MoveHalfTo(BPlusTreeLeafPage *recipient) {
  int sz = GetSize();
  int left_size = sz / 2;
  int right_size = sz - left_size;

  for (int i = 0; i < right_size; i++) {
    recipient->key_array_[i] = key_array_[left_size + i];
    recipient->rid_array_[i] = rid_array_[left_size + i];
  }
  recipient->SetSize(right_size);
  SetSize(left_size);

  if constexpr (LEAF_PAGE_TOMB_CNT > 0) {
    size_t kept = 0;
    recipient->num_tombstones_ = 0;
    auto split = static_cast<size_t>(left_size);
    for (size_t i = 0; i < num_tombstones_; i++) {
      if (tombstones_[i] < split) {
        tombstones_[kept++] = tombstones_[i];
      } else {
        recipient->tombstones_[recipient->num_tombstones_++] = tombstones_[i] - split;
      }
    }
    num_tombstones_ = kept;
  }
}

FULL_INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::MoveAllTo(BPlusTreeLeafPage *recipient) {
  int rsz = recipient->GetSize();
  int sz = GetSize();
  for (int i = 0; i < sz; i++) {
    recipient->key_array_[rsz + i] = key_array_[i];
    recipient->rid_array_[rsz + i] = rid_array_[i];
  }
  recipient->ChangeSizeBy(sz);
  recipient->SetNextPageId(next_page_id_);

  if constexpr (LEAF_PAGE_TOMB_CNT > 0) {
    // Donor tombstones are treated as newer than recipient tombstones.
    std::vector<size_t> donor_tombs;
    donor_tombs.reserve(num_tombstones_);
    for (size_t i = 0; i < num_tombstones_; i++) {
      donor_tombs.push_back(static_cast<size_t>(rsz) + tombstones_[i]);
    }
    for (size_t i = 0; i < donor_tombs.size(); i++) {
      if (recipient->num_tombstones_ == LEAF_PAGE_TOMB_CNT) {
        size_t victim = recipient->tombstones_[0];
        for (size_t j = 1; j < recipient->num_tombstones_; j++) {
          recipient->tombstones_[j - 1] = recipient->tombstones_[j];
        }
        recipient->num_tombstones_--;
        recipient->ErasePhysical(static_cast<int>(victim));
        for (size_t j = i; j < donor_tombs.size(); j++) {
          if (donor_tombs[j] > victim) {
            donor_tombs[j]--;
          }
        }
      }
      recipient->tombstones_[recipient->num_tombstones_++] = donor_tombs[i];
    }
    num_tombstones_ = 0;
  }
  SetSize(0);
}

FULL_INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::MoveFirstToEndOf(BPlusTreeLeafPage *recipient) {
  bool moved_is_tomb = RemoveTombstone(0);
  int new_idx = recipient->GetSize();
  recipient->key_array_[new_idx] = key_array_[0];
  recipient->rid_array_[new_idx] = rid_array_[0];
  recipient->ChangeSizeBy(1);

  ErasePhysical(0);

  if (moved_is_tomb) {
    recipient->AppendTombstone(static_cast<size_t>(new_idx));
  }
}

FULL_INDEX_TEMPLATE_ARGUMENTS
void B_PLUS_TREE_LEAF_PAGE_TYPE::MoveLastToFrontOf(BPlusTreeLeafPage *recipient) {
  int last_idx = GetSize() - 1;
  bool moved_is_tomb = RemoveTombstone(static_cast<size_t>(last_idx));

  int rsz = recipient->GetSize();
  for (int i = rsz; i > 0; i--) {
    recipient->key_array_[i] = recipient->key_array_[i - 1];
    recipient->rid_array_[i] = recipient->rid_array_[i - 1];
  }
  recipient->key_array_[0] = key_array_[last_idx];
  recipient->rid_array_[0] = rid_array_[last_idx];
  recipient->ChangeSizeBy(1);

  if constexpr (LEAF_PAGE_TOMB_CNT > 0) {
    for (size_t i = 0; i < recipient->num_tombstones_; i++) {
      recipient->tombstones_[i]++;
    }
  }
  ChangeSizeBy(-1);

  if (moved_is_tomb) {
    recipient->AppendTombstone(0);
  }
}

template class BPlusTreeLeafPage<GenericKey<4>, RID, GenericComparator<4>>;

template class BPlusTreeLeafPage<GenericKey<8>, RID, GenericComparator<8>>;
template class BPlusTreeLeafPage<GenericKey<8>, RID, GenericComparator<8>, 3>;
template class BPlusTreeLeafPage<GenericKey<8>, RID, GenericComparator<8>, 2>;
template class BPlusTreeLeafPage<GenericKey<8>, RID, GenericComparator<8>, 1>;
template class BPlusTreeLeafPage<GenericKey<8>, RID, GenericComparator<8>, -1>;

template class BPlusTreeLeafPage<GenericKey<16>, RID, GenericComparator<16>>;

template class BPlusTreeLeafPage<GenericKey<32>, RID, GenericComparator<32>>;

template class BPlusTreeLeafPage<GenericKey<64>, RID, GenericComparator<64>>;
}  // namespace bustub
