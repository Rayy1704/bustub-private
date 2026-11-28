//===----------------------------------------------------------------------===//
//
//                         BusTub
//
// b_plus_tree.cpp
//
// Identification: src/storage/index/b_plus_tree.cpp
//
// Copyright (c) 2015-2025, Carnegie Mellon University Database Group
//
//===----------------------------------------------------------------------===//

#include "storage/index/b_plus_tree.h"
#include "buffer/traced_buffer_pool_manager.h"
#include "storage/index/b_plus_tree_debug.h"

namespace bustub {

FULL_INDEX_TEMPLATE_ARGUMENTS
BPLUSTREE_TYPE::BPlusTree(std::string name, page_id_t header_page_id, BufferPoolManager *buffer_pool_manager,
                          const KeyComparator &comparator, int leaf_max_size, int internal_max_size)
    : bpm_(std::make_shared<TracedBufferPoolManager>(buffer_pool_manager)),
      index_name_(std::move(name)),
      comparator_(std::move(comparator)),
      leaf_max_size_(leaf_max_size),
      internal_max_size_(internal_max_size),
      header_page_id_(header_page_id) {
  WritePageGuard guard = bpm_->WritePage(header_page_id_);
  auto root_page = guard.AsMut<BPlusTreeHeaderPage>();
  root_page->root_page_id_ = INVALID_PAGE_ID;
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::IsEmpty() const -> bool {
  auto guard = bpm_->ReadPage(header_page_id_);
  return guard.template As<BPlusTreeHeaderPage>()->root_page_id_ == INVALID_PAGE_ID;
}

FULL_INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::ReleaseAncestors(Context *ctx) {
  ctx->header_page_ = std::nullopt;
  while (ctx->write_set_.size() > 1) {
    ctx->write_set_.pop_front();
  }
}

FULL_INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::ReleaseAll(Context *ctx) {
  ctx->header_page_ = std::nullopt;
  while (!ctx->write_set_.empty()) {
    ctx->write_set_.pop_front();
  }
  while (!ctx->read_set_.empty()) {
    ctx->read_set_.pop_front();
  }
}

/*****************************************************************************
 * SEARCH
 *****************************************************************************/
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::GetValue(const KeyType &key, std::vector<ValueType> *result) -> bool {
  auto header_guard = bpm_->ReadPage(header_page_id_);
  page_id_t cur_pid = header_guard.template As<BPlusTreeHeaderPage>()->root_page_id_;
  if (cur_pid == INVALID_PAGE_ID) {
    return false;
  }

  auto guard = bpm_->ReadPage(cur_pid);
  header_guard.Drop();

  while (!guard.template As<BPlusTreePage>()->IsLeafPage()) {
    auto *internal = guard.template As<InternalPage>();
    page_id_t child_pid = internal->Lookup(key, comparator_);
    auto child_guard = bpm_->ReadPage(child_pid);
    guard = std::move(child_guard);
  }

  ValueType val;
  if (guard.template As<LeafPage>()->Lookup(key, &val, comparator_)) {
    result->push_back(val);
    return true;
  }
  return false;
}

/*****************************************************************************
 * INSERTION
 *****************************************************************************/
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::InsertPessimistic(const KeyType &key, const ValueType &value) -> bool {
  Context ctx;
  ctx.header_page_ = bpm_->WritePage(header_page_id_);
  auto *header = ctx.header_page_->AsMut<BPlusTreeHeaderPage>();
  ctx.root_page_id_ = header->root_page_id_;

  if (ctx.root_page_id_ == INVALID_PAGE_ID) {
    page_id_t new_root_id = bpm_->NewPage();
    auto root_guard = bpm_->WritePage(new_root_id);
    auto *leaf = root_guard.template AsMut<LeafPage>();
    leaf->Init(leaf_max_size_);
    leaf->Insert(key, value, comparator_);
    header->root_page_id_ = new_root_id;
    ReleaseAll(&ctx);
    return true;
  }

  ctx.write_set_.push_back(bpm_->WritePage(ctx.root_page_id_));
  while (true) {
    auto *page = ctx.write_set_.back().template AsMut<BPlusTreePage>();
    if (page->IsLeafPage()) {
      if (page->GetSize() + 1 < page->GetMaxSize()) {
        ReleaseAncestors(&ctx);
      }
      break;
    }
    if (page->GetSize() < page->GetMaxSize()) {
      ReleaseAncestors(&ctx);
    }
    auto *internal = ctx.write_set_.back().template AsMut<InternalPage>();
    page_id_t child_pid = internal->Lookup(key, comparator_);
    ctx.write_set_.push_back(bpm_->WritePage(child_pid));
  }

  auto leaf_guard = std::move(ctx.write_set_.back());
  ctx.write_set_.pop_back();
  auto *leaf = leaf_guard.template AsMut<LeafPage>();

  if (!leaf->Insert(key, value, comparator_)) {
    ReleaseAll(&ctx);
    return false;
  }

  if (leaf->GetSize() < leaf->GetMaxSize()) {
    ReleaseAll(&ctx);
    return true;
  }

  // Split full leaf page.
  page_id_t new_leaf_id = bpm_->NewPage();
  auto new_leaf_guard = bpm_->WritePage(new_leaf_id);
  auto *new_leaf = new_leaf_guard.template AsMut<LeafPage>();
  new_leaf->Init(leaf_max_size_);
  leaf->MoveHalfTo(new_leaf);
  new_leaf->SetNextPageId(leaf->GetNextPageId());
  leaf->SetNextPageId(new_leaf_id);

  KeyType up_key = new_leaf->KeyAt(0);
  page_id_t old_child_id = leaf_guard.GetPageId();
  page_id_t new_child_id = new_leaf_id;
  leaf_guard.Drop();
  new_leaf_guard.Drop();

  while (!ctx.write_set_.empty()) {
    auto parent_guard = std::move(ctx.write_set_.back());
    ctx.write_set_.pop_back();
    auto *parent = parent_guard.template AsMut<InternalPage>();
    if (parent->GetSize() < parent->GetMaxSize()) {
      parent->InsertNodeAfter(old_child_id, up_key, new_child_id);
      ReleaseAll(&ctx);
      return true;
    }

    page_id_t new_int_id = bpm_->NewPage();
    auto new_int_guard = bpm_->WritePage(new_int_id);
    auto *new_int = new_int_guard.template AsMut<InternalPage>();
    new_int->Init(internal_max_size_);
    up_key = parent->SplitAndInsert(new_int, up_key, new_child_id, comparator_);
    old_child_id = parent_guard.GetPageId();
    new_child_id = new_int_id;
  }

  // Root split: allocate a new internal root.
  BUSTUB_ASSERT(ctx.header_page_.has_value(), "header page must be latched on root split");
  page_id_t new_root_id = bpm_->NewPage();
  auto new_root_guard = bpm_->WritePage(new_root_id);
  auto *new_root = new_root_guard.template AsMut<InternalPage>();
  new_root->Init(internal_max_size_);
  new_root->PopulateNewRoot(old_child_id, up_key, new_child_id);
  ctx.header_page_->AsMut<BPlusTreeHeaderPage>()->root_page_id_ = new_root_id;
  ReleaseAll(&ctx);
  return true;
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::InsertOptimistic(const KeyType &key, const ValueType &value) -> std::optional<bool> {
  auto header_guard = bpm_->ReadPage(header_page_id_);
  page_id_t cur_pid = header_guard.template As<BPlusTreeHeaderPage>()->root_page_id_;
  if (cur_pid == INVALID_PAGE_ID) {
    return std::nullopt;
  }

  auto cur_guard = bpm_->ReadPage(cur_pid);
  if (cur_guard.template As<BPlusTreePage>()->IsLeafPage()) {
    cur_guard.Drop();
    auto leaf_guard = bpm_->WritePage(cur_pid);
    header_guard.Drop();
    auto *leaf = leaf_guard.template AsMut<LeafPage>();
    int idx = leaf->KeyIndex(key, comparator_);
    bool exists_physically = idx < leaf->GetSize() && comparator_(leaf->KeyAt(idx), key) == 0;
    if (exists_physically || leaf->GetSize() + 1 < leaf->GetMaxSize()) {
      return leaf->Insert(key, value, comparator_);
    }
    return std::nullopt;
  }

  header_guard.Drop();
  while (true) {
    auto *internal = cur_guard.template As<InternalPage>();
    page_id_t child_pid = internal->Lookup(key, comparator_);
    auto child_guard = bpm_->ReadPage(child_pid);
    if (!child_guard.template As<BPlusTreePage>()->IsLeafPage()) {
      cur_guard = std::move(child_guard);
      continue;
    }

    // Hold parent read latch while upgrading child to write latch so child cannot split or vanish.
    child_guard.Drop();
    auto leaf_guard = bpm_->WritePage(child_pid);
    cur_guard.Drop();
    auto *leaf = leaf_guard.template AsMut<LeafPage>();
    int idx = leaf->KeyIndex(key, comparator_);
    bool exists_physically = idx < leaf->GetSize() && comparator_(leaf->KeyAt(idx), key) == 0;
    if (exists_physically || leaf->GetSize() + 1 < leaf->GetMaxSize()) {
      return leaf->Insert(key, value, comparator_);
    }
    return std::nullopt;
  }
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::Insert(const KeyType &key, const ValueType &value) -> bool {
  if (auto res = InsertOptimistic(key, value); res.has_value()) {
    return res.value();
  }
  return InsertPessimistic(key, value);
}

/*****************************************************************************
 * REMOVE
 *****************************************************************************/
FULL_INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::RebalanceInternal(Context *ctx) {
  while (!ctx->write_set_.empty()) {
    auto cur_guard = std::move(ctx->write_set_.back());
    ctx->write_set_.pop_back();
    page_id_t node_pid = cur_guard.GetPageId();
    auto *node = cur_guard.template AsMut<InternalPage>();

    if (ctx->IsRootPage(node_pid)) {
      if (node->GetSize() == 1) {
        page_id_t new_root_id = node->ValueAt(0);
        BUSTUB_ASSERT(ctx->header_page_.has_value(), "header page must be latched on root shrink");
        ctx->header_page_->AsMut<BPlusTreeHeaderPage>()->root_page_id_ = new_root_id;
        cur_guard.Drop();
        bpm_->DeletePage(node_pid);
      }
      return;
    }

    if (node->GetSize() >= node->GetMinSize()) {
      return;
    }

    auto &parent_guard = ctx->write_set_.back();
    auto *parent = parent_guard.template AsMut<InternalPage>();
    int child_idx = parent->ValueIndex(node_pid);

    if (child_idx > 0) {
      // Acquire left sibling before current node to keep sibling latching strictly left-to-right.
      page_id_t left_pid = parent->ValueAt(child_idx - 1);
      cur_guard.Drop();
      auto left_guard = bpm_->WritePage(left_pid);
      cur_guard = bpm_->WritePage(node_pid);
      node = cur_guard.template AsMut<InternalPage>();
      auto *left = left_guard.template AsMut<InternalPage>();
      KeyType sep_key = parent->KeyAt(child_idx);

      if (left->GetSize() > left->GetMinSize()) {
        KeyType new_sep = left->KeyAt(left->GetSize() - 1);
        left->MoveLastToFrontOf(node, sep_key);
        parent->SetKeyAt(child_idx, new_sep);
        return;
      }
      node->MoveAllTo(left, sep_key);
      cur_guard.Drop();
      bpm_->DeletePage(node_pid);
      parent->RemoveAt(child_idx);
    } else {
      page_id_t right_pid = parent->ValueAt(1);
      auto right_guard = bpm_->WritePage(right_pid);
      auto *right = right_guard.template AsMut<InternalPage>();
      KeyType sep_key = parent->KeyAt(1);

      if (right->GetSize() > right->GetMinSize()) {
        KeyType new_sep = right->KeyAt(1);
        right->MoveFirstToEndOf(node, sep_key);
        parent->SetKeyAt(1, new_sep);
        return;
      }
      right->MoveAllTo(node, sep_key);
      right_guard.Drop();
      bpm_->DeletePage(right_pid);
      parent->RemoveAt(1);
    }
  }
}

FULL_INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::RemovePessimistic(const KeyType &key) {
  Context ctx;
  ctx.header_page_ = bpm_->WritePage(header_page_id_);
  ctx.root_page_id_ = ctx.header_page_->AsMut<BPlusTreeHeaderPage>()->root_page_id_;
  if (ctx.root_page_id_ == INVALID_PAGE_ID) {
    ReleaseAll(&ctx);
    return;
  }

  ctx.write_set_.push_back(bpm_->WritePage(ctx.root_page_id_));
  while (true) {
    auto *page = ctx.write_set_.back().template AsMut<BPlusTreePage>();
    page_id_t pid = ctx.write_set_.back().GetPageId();
    if (page->IsLeafPage()) {
      auto *leaf = ctx.write_set_.back().template AsMut<LeafPage>();
      bool has_tomb_room = LEAF_PAGE_TOMB_CNT > 0 && leaf->GetTombstoneCount() < LEAF_PAGE_TOMB_CNT;
      bool safe = has_tomb_room || (ctx.IsRootPage(pid) ? leaf->GetSize() > 1 : leaf->GetSize() > leaf->GetMinSize());
      if (safe) {
        ReleaseAncestors(&ctx);
      }
      break;
    }

    bool safe = ctx.IsRootPage(pid) ? page->GetSize() > 2 : page->GetSize() > page->GetMinSize();
    if (safe) {
      ReleaseAncestors(&ctx);
    }
    auto *internal = ctx.write_set_.back().template AsMut<InternalPage>();
    page_id_t child_pid = internal->Lookup(key, comparator_);
    ctx.write_set_.push_back(bpm_->WritePage(child_pid));
  }

  auto leaf_guard = std::move(ctx.write_set_.back());
  ctx.write_set_.pop_back();
  page_id_t cur_pid = leaf_guard.GetPageId();
  auto *leaf = leaf_guard.template AsMut<LeafPage>();

  if (!leaf->Remove(key, comparator_)) {
    ReleaseAll(&ctx);
    return;
  }

  if (ctx.IsRootPage(cur_pid)) {
    if (leaf->GetSize() == 0) {
      BUSTUB_ASSERT(ctx.header_page_.has_value(), "header page must be latched on empty root");
      ctx.header_page_->AsMut<BPlusTreeHeaderPage>()->root_page_id_ = INVALID_PAGE_ID;
      leaf_guard.Drop();
      bpm_->DeletePage(cur_pid);
    }
    ReleaseAll(&ctx);
    return;
  }

  bool parent_shrunk = false;
  while (!ctx.IsRootPage(cur_pid) && leaf->GetSize() < leaf->GetMinSize()) {
    auto &parent_guard = ctx.write_set_.back();
    auto *parent = parent_guard.template AsMut<InternalPage>();
    if (parent->GetSize() <= 1) {
      break;
    }
    int child_idx = parent->ValueIndex(cur_pid);

    if (child_idx > 0) {
      page_id_t left_pid = parent->ValueAt(child_idx - 1);
      leaf_guard.Drop();
      auto left_guard = bpm_->WritePage(left_pid);
      leaf_guard = bpm_->WritePage(cur_pid);
      leaf = leaf_guard.template AsMut<LeafPage>();
      auto *left_leaf = left_guard.template AsMut<LeafPage>();

      if (left_leaf->GetSize() > left_leaf->GetMinSize()) {
        left_leaf->MoveLastToFrontOf(leaf);
        parent->SetKeyAt(child_idx, leaf->KeyAt(0));
      } else {
        leaf->MoveAllTo(left_leaf);
        page_id_t dead_pid = cur_pid;
        leaf_guard.Drop();
        bpm_->DeletePage(dead_pid);
        parent->RemoveAt(child_idx);
        parent_shrunk = true;

        cur_pid = left_pid;
        leaf_guard = std::move(left_guard);
        leaf = leaf_guard.template AsMut<LeafPage>();
        if (ctx.IsRootPage(parent_guard.GetPageId()) && parent->GetSize() == 1) {
          page_id_t old_root_id = parent_guard.GetPageId();
          ctx.header_page_->AsMut<BPlusTreeHeaderPage>()->root_page_id_ = cur_pid;
          ctx.root_page_id_ = cur_pid;
          ctx.write_set_.pop_back();
          bpm_->DeletePage(old_root_id);
          parent_shrunk = false;
          break;
        }
      }
    } else {
      page_id_t right_pid = parent->ValueAt(1);
      auto right_guard = bpm_->WritePage(right_pid);
      auto *right_leaf = right_guard.template AsMut<LeafPage>();

      if (right_leaf->GetSize() > right_leaf->GetMinSize()) {
        right_leaf->MoveFirstToEndOf(leaf);
        parent->SetKeyAt(1, right_leaf->KeyAt(0));
      } else {
        right_leaf->MoveAllTo(leaf);
        right_guard.Drop();
        bpm_->DeletePage(right_pid);
        parent->RemoveAt(1);
        parent_shrunk = true;

        if (ctx.IsRootPage(parent_guard.GetPageId()) && parent->GetSize() == 1) {
          page_id_t old_root_id = parent_guard.GetPageId();
          ctx.header_page_->AsMut<BPlusTreeHeaderPage>()->root_page_id_ = cur_pid;
          ctx.root_page_id_ = cur_pid;
          ctx.write_set_.pop_back();
          bpm_->DeletePage(old_root_id);
          parent_shrunk = false;
          break;
        }
      }
    }
  }

  leaf_guard.Drop();
  if (parent_shrunk) {
    RebalanceInternal(&ctx);
  }
  ReleaseAll(&ctx);
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::RemoveOptimistic(const KeyType &key) -> bool {
  auto header_guard = bpm_->ReadPage(header_page_id_);
  page_id_t cur_pid = header_guard.template As<BPlusTreeHeaderPage>()->root_page_id_;
  if (cur_pid == INVALID_PAGE_ID) {
    return true;
  }

  auto cur_guard = bpm_->ReadPage(cur_pid);
  if (cur_guard.template As<BPlusTreePage>()->IsLeafPage()) {
    cur_guard.Drop();
    auto leaf_guard = bpm_->WritePage(cur_pid);
    header_guard.Drop();
    auto *leaf = leaf_guard.template AsMut<LeafPage>();
    bool has_tomb_room = LEAF_PAGE_TOMB_CNT > 0 && leaf->GetTombstoneCount() < LEAF_PAGE_TOMB_CNT;
    if (has_tomb_room || leaf->GetSize() > 1) {
      leaf->Remove(key, comparator_);
      return true;
    }
    ValueType tmp;
    return !leaf->Lookup(key, &tmp, comparator_);
  }

  header_guard.Drop();
  while (true) {
    auto *internal = cur_guard.template As<InternalPage>();
    page_id_t child_pid = internal->Lookup(key, comparator_);
    auto child_guard = bpm_->ReadPage(child_pid);
    if (!child_guard.template As<BPlusTreePage>()->IsLeafPage()) {
      cur_guard = std::move(child_guard);
      continue;
    }

    child_guard.Drop();
    auto leaf_guard = bpm_->WritePage(child_pid);
    cur_guard.Drop();
    auto *leaf = leaf_guard.template AsMut<LeafPage>();
    bool has_tomb_room = LEAF_PAGE_TOMB_CNT > 0 && leaf->GetTombstoneCount() < LEAF_PAGE_TOMB_CNT;
    if (has_tomb_room || leaf->GetSize() > leaf->GetMinSize()) {
      leaf->Remove(key, comparator_);
      return true;
    }
    ValueType tmp;
    return !leaf->Lookup(key, &tmp, comparator_);
  }
}

FULL_INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::Remove(const KeyType &key) {
  if (!RemoveOptimistic(key)) {
    RemovePessimistic(key);
  }
}

/*****************************************************************************
 * INDEX ITERATOR
 *****************************************************************************/
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::Begin() -> INDEXITERATOR_TYPE {
  auto header_guard = bpm_->ReadPage(header_page_id_);
  page_id_t cur_pid = header_guard.template As<BPlusTreeHeaderPage>()->root_page_id_;
  if (cur_pid == INVALID_PAGE_ID) {
    return End();
  }

  auto guard = bpm_->ReadPage(cur_pid);
  header_guard.Drop();
  while (!guard.template As<BPlusTreePage>()->IsLeafPage()) {
    page_id_t child_pid = guard.template As<InternalPage>()->ValueAt(0);
    auto child_guard = bpm_->ReadPage(child_pid);
    guard = std::move(child_guard);
  }
  return INDEXITERATOR_TYPE(bpm_, std::move(guard), 0);
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::Begin(const KeyType &key) -> INDEXITERATOR_TYPE {
  auto header_guard = bpm_->ReadPage(header_page_id_);
  page_id_t cur_pid = header_guard.template As<BPlusTreeHeaderPage>()->root_page_id_;
  if (cur_pid == INVALID_PAGE_ID) {
    return End();
  }

  auto guard = bpm_->ReadPage(cur_pid);
  header_guard.Drop();
  while (!guard.template As<BPlusTreePage>()->IsLeafPage()) {
    page_id_t child_pid = guard.template As<InternalPage>()->Lookup(key, comparator_);
    auto child_guard = bpm_->ReadPage(child_pid);
    guard = std::move(child_guard);
  }
  int idx = guard.template As<LeafPage>()->KeyIndex(key, comparator_);
  return INDEXITERATOR_TYPE(bpm_, std::move(guard), idx);
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::End() -> INDEXITERATOR_TYPE { return INDEXITERATOR_TYPE(); }

FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::GetRootPageId() -> page_id_t {
  auto guard = bpm_->ReadPage(header_page_id_);
  return guard.template As<BPlusTreeHeaderPage>()->root_page_id_;
}

template class BPlusTree<GenericKey<4>, RID, GenericComparator<4>>;

template class BPlusTree<GenericKey<8>, RID, GenericComparator<8>>;
template class BPlusTree<GenericKey<8>, RID, GenericComparator<8>, 3>;
template class BPlusTree<GenericKey<8>, RID, GenericComparator<8>, 2>;
template class BPlusTree<GenericKey<8>, RID, GenericComparator<8>, 1>;
template class BPlusTree<GenericKey<8>, RID, GenericComparator<8>, -1>;

template class BPlusTree<GenericKey<16>, RID, GenericComparator<16>>;

template class BPlusTree<GenericKey<32>, RID, GenericComparator<32>>;

template class BPlusTree<GenericKey<64>, RID, GenericComparator<64>>;

}  // namespace bustub
