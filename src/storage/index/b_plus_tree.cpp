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
  ReadPageGuard guard = bpm_->ReadPage(header_page_id_);
  return guard.As<BPlusTreeHeaderPage>()->root_page_id_ == INVALID_PAGE_ID;
}

/*****************************************************************************
 * HELPERS
 *****************************************************************************/
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::IsSafe(const BPlusTreePage *page, bool is_root, bool is_insert) const -> bool {
  if (is_insert) {
    if (page->IsLeafPage()) {
      return page->GetSize() < page->GetMaxSize() - 1;
    }
    return page->GetSize() < page->GetMaxSize();  // internal splits only when already full
  }
  if (is_root) {
    if (page->IsLeafPage()) {
      return reinterpret_cast<const LeafPage *>(page)->GetLiveSize() > 1;
    }
    return page->GetSize() > 2;
  }
  return page->GetSize() > page->GetMinSize();
}
/**
 * Write-latch crabbing from the header page down to the leaf. Ancestors (including the header) are
 * released as soon as a safe node is reached. Returns false if the tree is empty (header stays latched).
 */
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::Descend(const KeyType &key, Context *ctx, bool is_insert) -> bool {
  ctx->header_page_ = bpm_->WritePage(header_page_id_);
  page_id_t pid = ctx->header_page_->As<BPlusTreeHeaderPage>()->root_page_id_;
  ctx->root_page_id_ = pid;
  if (pid == INVALID_PAGE_ID) {
    return false;
  }
  WritePageGuard guard = bpm_->WritePage(pid);
  while (true) {
    const auto *page = guard.As<BPlusTreePage>();
    if (IsSafe(page, pid == ctx->root_page_id_, is_insert)) {
      ctx->header_page_ = std::nullopt;
      while (!ctx->write_set_.empty()) {
        ctx->write_set_.pop_front();
      }
    }
    bool is_leaf = page->IsLeafPage();
    ctx->write_set_.push_back(std::move(guard));
    if (is_leaf) {
      break;
    }
    page_id_t child = ctx->write_set_.back().template As<InternalPage>()->Lookup(key, comparator_);
    guard = bpm_->WritePage(child);
    pid = child;
  }
  return true;
}

/*****************************************************************************
 * SEARCH
 *****************************************************************************/
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::GetValue(const KeyType &key, std::vector<ValueType> *result) -> bool {
  Context ctx;
  ReadPageGuard guard = bpm_->ReadPage(header_page_id_);
  page_id_t root = guard.As<BPlusTreeHeaderPage>()->root_page_id_;
  if (root == INVALID_PAGE_ID) {
    return false;
  }
  {
    ReadPageGuard child = bpm_->ReadPage(root);
    guard = std::move(child);
  }
  while (!guard.As<BPlusTreePage>()->IsLeafPage()) {
    page_id_t next = guard.As<InternalPage>()->Lookup(key, comparator_);
    ReadPageGuard child = bpm_->ReadPage(next);
    guard = std::move(child);
  }
  ValueType v;
  if (guard.As<LeafPage>()->GetValue(key, comparator_, &v)) {
    result->push_back(v);
    return true;
  }
  return false;
}

/*****************************************************************************
 * INSERTION
 *****************************************************************************/
FULL_INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::InsertIntoParent(Context *ctx, page_id_t left_id, const KeyType &sep_in, page_id_t right_id) {
  KeyType sep = sep_in;
  while (true) {
    if (ctx->write_set_.empty()) {
      // left_id was the root: grow the tree
      BUSTUB_ASSERT(ctx->header_page_.has_value(), "root split without header latch");
      page_id_t new_root_id = bpm_->NewPage();
      WritePageGuard rg = bpm_->WritePage(new_root_id);
      auto *root = rg.AsMut<InternalPage>();
      root->Init(internal_max_size_);
      root->PopulateNewRoot(left_id, sep, right_id);
      ctx->header_page_->AsMut<BPlusTreeHeaderPage>()->root_page_id_ = new_root_id;
      ctx->root_page_id_ = new_root_id;
      return;
    }
    auto &pg = ctx->write_set_.back();
    auto *parent = pg.template AsMut<InternalPage>();
    int idx = parent->ValueIndex(left_id);
    if (parent->GetSize() < parent->GetMaxSize()) {
      parent->InsertAt(idx + 1, sep, right_id);
      return;
    }
    page_id_t new_id = bpm_->NewPage();
    WritePageGuard ng = bpm_->WritePage(new_id);
    auto *new_node = ng.AsMut<InternalPage>();
    new_node->Init(internal_max_size_);
    parent->InsertAndSplit(idx + 1, sep, right_id, new_node);
    sep = new_node->KeyAt(0);
    left_id = pg.GetPageId();
    right_id = new_id;
    ctx->write_set_.pop_back();
  }
}
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::OptimisticInsert(const KeyType &key, const ValueType &value, bool *result) -> bool {
  ReadPageGuard parent = bpm_->ReadPage(header_page_id_);
  page_id_t pid = parent.As<BPlusTreeHeaderPage>()->root_page_id_;
  if (pid == INVALID_PAGE_ID) {
    return false;  // empty tree: use the pessimistic path
  }
  while (true) {
    ReadPageGuard cur = bpm_->ReadPage(pid);
    if (cur.As<BPlusTreePage>()->IsLeafPage()) {
      cur.Drop();
      // The parent read latch is still held, so this leaf can't be split or merged away
      // between dropping the read latch and taking the write latch.
      WritePageGuard wg = bpm_->WritePage(pid);
      parent.Drop();
      auto *leaf = wg.AsMut<LeafPage>();
      if (leaf->GetSize() >= leaf->GetMaxSize() - 1) {
        return false;  // might split: retry pessimistically
      }
      *result = leaf->Insert(key, value, comparator_);
      return true;
    }
    pid = cur.As<InternalPage>()->Lookup(key, comparator_);
    parent = std::move(cur);
  }
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::OptimisticRemove(const KeyType &key) -> bool {
  ReadPageGuard parent = bpm_->ReadPage(header_page_id_);
  page_id_t pid = parent.As<BPlusTreeHeaderPage>()->root_page_id_;
  if (pid == INVALID_PAGE_ID) {
    return true;  // nothing to remove
  }
  page_id_t root = pid;
  while (true) {
    ReadPageGuard cur = bpm_->ReadPage(pid);
    if (cur.As<BPlusTreePage>()->IsLeafPage()) {
      cur.Drop();
      WritePageGuard wg = bpm_->WritePage(pid);
      parent.Drop();
      auto *leaf = wg.AsMut<LeafPage>();
      // Root leaf and leaves that could underflow take the pessimistic path.
      if (pid == root || leaf->GetSize() <= leaf->GetMinSize()) {
        return false;
      }
      leaf->Remove(key, comparator_);
      return true;
    }
    pid = cur.As<InternalPage>()->Lookup(key, comparator_);
    parent = std::move(cur);
  }
}
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::Insert(const KeyType &key, const ValueType &value) -> bool {
  bool res = false;
  if (OptimisticInsert(key, value, &res)) {
    return res;
  }
  Context ctx;
  if (!Descend(key, &ctx, true)) {
    // empty tree: header is latched
    page_id_t new_id = bpm_->NewPage();
    WritePageGuard g = bpm_->WritePage(new_id);
    auto *leaf = g.AsMut<LeafPage>();
    leaf->Init(leaf_max_size_);
    leaf->Insert(key, value, comparator_);
    ctx.header_page_->AsMut<BPlusTreeHeaderPage>()->root_page_id_ = new_id;
    return true;
  }

  auto &lg = ctx.write_set_.back();
  auto *leaf = lg.template AsMut<LeafPage>();
  if (!leaf->Insert(key, value, comparator_)) {
    return false;
  }
  if (leaf->GetSize() < leaf->GetMaxSize()) {
    return true;
  }

  // split the leaf
  page_id_t new_id = bpm_->NewPage();
  WritePageGuard ng = bpm_->WritePage(new_id);
  auto *new_leaf = ng.AsMut<LeafPage>();
  new_leaf->Init(leaf_max_size_);
  leaf->MoveHalfTo(new_leaf);
  new_leaf->SetNextPageId(leaf->GetNextPageId());
  leaf->SetNextPageId(new_id);
  KeyType sep = new_leaf->KeyAt(0);
  page_id_t left_id = lg.GetPageId();
  ctx.write_set_.pop_back();
  InsertIntoParent(&ctx, left_id, sep, new_id);
  return true;
}

/*****************************************************************************
 * REMOVE
 *****************************************************************************/
FULL_INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::FixAfterRemove(Context *ctx) {
  while (true) {
    auto &ng = ctx->write_set_.back();
    page_id_t nid = ng.GetPageId();
    auto *node = ng.template AsMut<BPlusTreePage>();

    if (ctx->IsRootPage(nid)) {
      if (!ctx->header_page_.has_value()) {
        return;
      }
      auto *header = ctx->header_page_->template AsMut<BPlusTreeHeaderPage>();
      if (node->IsLeafPage()) {
        auto *leaf = ng.template AsMut<LeafPage>();
        if (leaf->GetLiveSize() == 0) {
          leaf->ApplyAllTombstones();
          header->root_page_id_ = INVALID_PAGE_ID;
          ctx->write_set_.pop_back();
          bpm_->DeletePage(nid);
        }
      } else if (node->GetSize() == 1) {
        header->root_page_id_ = ng.template As<InternalPage>()->ValueAt(0);
        ctx->write_set_.pop_back();
        bpm_->DeletePage(nid);
      }
      return;
    }

    if (node->GetSize() >= node->GetMinSize() || ctx->write_set_.size() < 2) {
      return;
    }
    auto &pg = ctx->write_set_[ctx->write_set_.size() - 2];
    auto *parent = pg.template AsMut<InternalPage>();
    if (parent->GetSize() < 2) {
      return;
    }
    int idx = parent->ValueIndex(nid);
    bool sib_left = idx > 0;
    int sib_idx = sib_left ? idx - 1 : idx + 1;
    page_id_t sid = parent->ValueAt(sib_idx);
    WritePageGuard sg = bpm_->WritePage(sid);
    int right_idx = sib_left ? idx : sib_idx;
    WritePageGuard &lg = sib_left ? sg : ng;
    WritePageGuard &rg = sib_left ? ng : sg;

    bool merged = false;
    if (node->IsLeafPage()) {
      auto *l = lg.template AsMut<LeafPage>();
      auto *r = rg.template AsMut<LeafPage>();
      if (l->GetSize() + r->GetSize() < l->GetMaxSize()) {
        r->MoveAllTo(l);  // leaf version: one argument
        merged = true;
      } else {
        KeyType k;
        ValueType v;
        bool t;
        if (sib_left) {
          l->PopBack(&k, &v, &t);
          r->PushFront(k, v, t);
        } else {
          r->PopFront(&k, &v, &t);
          l->PushBack(k, v, t);
        }
        parent->SetKeyAt(right_idx, r->KeyAt(0));
      }
    } else {
      auto *l = lg.template AsMut<InternalPage>();
      auto *r = rg.template AsMut<InternalPage>();
      if (l->GetSize() + r->GetSize() <= l->GetMaxSize()) {
        r->MoveAllTo(l, parent->KeyAt(right_idx));  // internal version: two arguments
        merged = true;
      } else if (sib_left) {
        int last = l->GetSize() - 1;
        KeyType k = l->KeyAt(last);
        page_id_t v = l->ValueAt(last);
        l->ChangeSizeBy(-1);
        r->InsertAt(0, k, v);
        r->SetKeyAt(1, parent->KeyAt(right_idx));
        parent->SetKeyAt(right_idx, k);
      } else {
        l->InsertAt(l->GetSize(), parent->KeyAt(right_idx), r->ValueAt(0));
        parent->SetKeyAt(right_idx, r->KeyAt(1));
        r->RemoveAt(0);
      }
    }

    if (!merged) {
      return;
    }
    parent->RemoveAt(right_idx);
    page_id_t dead = sib_left ? nid : sid;
    if (sib_left) {
      ctx->write_set_.pop_back();  // drops node (the right page)
      sg.Drop();
    } else {
      sg.Drop();
      ctx->write_set_.pop_back();  // drops node (the left page)
    }
    bpm_->DeletePage(dead);
  }
}

FULL_INDEX_TEMPLATE_ARGUMENTS
void BPLUSTREE_TYPE::Remove(const KeyType &key) {
  if (OptimisticRemove(key)) {
    return;
  }
  Context ctx;
  if (!Descend(key, &ctx, false)) {
    return;
  }
  auto *leaf = ctx.write_set_.back().template AsMut<LeafPage>();
  if (!leaf->Remove(key, comparator_)) {
    return;
  }
  FixAfterRemove(&ctx);
}

/*****************************************************************************
 * INDEX ITERATOR (Task 3)
 *****************************************************************************/
FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::Begin() -> INDEXITERATOR_TYPE {
  ReadPageGuard guard = bpm_->ReadPage(header_page_id_);
  page_id_t root = guard.As<BPlusTreeHeaderPage>()->root_page_id_;
  if (root == INVALID_PAGE_ID) {
    return INDEXITERATOR_TYPE();
  }
  {
    ReadPageGuard child = bpm_->ReadPage(root);
    guard = std::move(child);
  }
  while (!guard.As<BPlusTreePage>()->IsLeafPage()) {
    page_id_t next = guard.As<InternalPage>()->ValueAt(0);
    ReadPageGuard child = bpm_->ReadPage(next);
    guard = std::move(child);
  }
  return INDEXITERATOR_TYPE(bpm_.get(), std::move(guard), 0);
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::Begin(const KeyType &key) -> INDEXITERATOR_TYPE {
  ReadPageGuard guard = bpm_->ReadPage(header_page_id_);
  page_id_t root = guard.As<BPlusTreeHeaderPage>()->root_page_id_;
  if (root == INVALID_PAGE_ID) {
    return INDEXITERATOR_TYPE();
  }
  {
    ReadPageGuard child = bpm_->ReadPage(root);
    guard = std::move(child);
  }
  while (!guard.As<BPlusTreePage>()->IsLeafPage()) {
    page_id_t next = guard.As<InternalPage>()->Lookup(key, comparator_);
    ReadPageGuard child = bpm_->ReadPage(next);
    guard = std::move(child);
  }
  int idx = guard.As<LeafPage>()->KeyIndex(key, comparator_);
  return INDEXITERATOR_TYPE(bpm_.get(), std::move(guard), idx);
}

FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::End() -> INDEXITERATOR_TYPE { return INDEXITERATOR_TYPE(); }

FULL_INDEX_TEMPLATE_ARGUMENTS
auto BPLUSTREE_TYPE::GetRootPageId() -> page_id_t {
  ReadPageGuard guard = bpm_->ReadPage(header_page_id_);
  return guard.As<BPlusTreeHeaderPage>()->root_page_id_;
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