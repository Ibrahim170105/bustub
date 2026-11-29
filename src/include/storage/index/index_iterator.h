#pragma once
#include <utility>
#include "buffer/traced_buffer_pool_manager.h"
#include "common/config.h"
#include "common/macros.h"
#include "storage/page/b_plus_tree_leaf_page.h"
#include "storage/page/page_guard.h"

namespace bustub {

#define INDEXITERATOR_TYPE IndexIterator<KeyType, ValueType, KeyComparator, NumTombs>
#define SHORT_INDEXITERATOR_TYPE IndexIterator<KeyType, ValueType, KeyComparator>

FULL_INDEX_TEMPLATE_ARGUMENTS_DEFN
class IndexIterator {
  using LeafPage = BPlusTreeLeafPage<KeyType, ValueType, KeyComparator, NumTombs>;

 public:
  /** End iterator. */
  IndexIterator() = default;

  /** Positions at `index` in the leaf held by `guard`, then skips tombstones / moves across leaves. */
  IndexIterator(TracedBufferPoolManager *bpm, ReadPageGuard guard, int index)
      : bpm_(bpm), guard_(std::move(guard)), page_id_(guard_.GetPageId()), index_(index) {
    Normalize();
  }

  IndexIterator(IndexIterator &&) noexcept = default;
  auto operator=(IndexIterator &&) noexcept -> IndexIterator & = default;
  IndexIterator(const IndexIterator &) = delete;
  auto operator=(const IndexIterator &) -> IndexIterator & = delete;

  ~IndexIterator() = default;  // NOLINT

  auto IsEnd() -> bool { return page_id_ == INVALID_PAGE_ID; }

  auto operator*() -> std::pair<const KeyType &, const ValueType &> {
    const auto *leaf = guard_.template As<LeafPage>();
    return {leaf->KeyRefAt(index_), leaf->ValueRefAt(index_)};
  }

  auto operator++() -> IndexIterator & {
    if (page_id_ != INVALID_PAGE_ID) {
      index_++;
      Normalize();
    }
    return *this;
  }

  auto operator==(const IndexIterator &itr) const -> bool {
    return page_id_ == itr.page_id_ && index_ == itr.index_;
  }

  auto operator!=(const IndexIterator &itr) const -> bool { return !(*this == itr); }

 private:
  /** Skip tombstoned entries; hop to the next leaf when the current one is exhausted; become End at the last leaf. */
  void Normalize() {
    while (page_id_ != INVALID_PAGE_ID) {
      const auto *leaf = guard_.template As<LeafPage>();
      while (index_ < leaf->GetSize() && leaf->IsTombstoned(index_)) {
        index_++;
      }
      if (index_ < leaf->GetSize()) {
        return;
      }
      page_id_t next = leaf->GetNextPageId();
      if (next == INVALID_PAGE_ID) {
        guard_.Drop();
        page_id_ = INVALID_PAGE_ID;
        index_ = 0;
        return;
      }
      ReadPageGuard next_guard = bpm_->ReadPage(next);  // take the sibling before releasing the current leaf
      guard_ = std::move(next_guard);
      page_id_ = next;
      index_ = 0;
    }
  }

  TracedBufferPoolManager *bpm_{nullptr};
  ReadPageGuard guard_;
  page_id_t page_id_{INVALID_PAGE_ID};
  int index_{0};
};

}  // namespace bustub