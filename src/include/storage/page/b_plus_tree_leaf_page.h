#pragma once

#include <string>
#include <utility>
#include <vector>

#include "storage/page/b_plus_tree_page.h"

namespace bustub {

#define B_PLUS_TREE_LEAF_PAGE_TYPE BPlusTreeLeafPage<KeyType, ValueType, KeyComparator, NumTombs>
#define LEAF_PAGE_HEADER_SIZE 16
#define LEAF_PAGE_DEFAULT_TOMB_CNT 0
#define LEAF_PAGE_TOMB_CNT ((NumTombs < 0) ? LEAF_PAGE_DEFAULT_TOMB_CNT : NumTombs)
#define LEAF_PAGE_SLOT_CNT                                                                               \
  ((BUSTUB_PAGE_SIZE - LEAF_PAGE_HEADER_SIZE - sizeof(size_t) - (LEAF_PAGE_TOMB_CNT * sizeof(size_t))) / \
   (sizeof(KeyType) + sizeof(ValueType)))  // NOLINT

/**
 * Tombstone design: tombstones_[0..num_tombstones_) hold indexes into key_array_ / rid_array_,
 * ordered oldest (index 0) to newest. size_ counts physical entries (including tombstoned ones).
 */
FULL_INDEX_TEMPLATE_ARGUMENTS_DEFN
class BPlusTreeLeafPage : public BPlusTreePage {
 public:
  BPlusTreeLeafPage() = delete;
  BPlusTreeLeafPage(const BPlusTreeLeafPage &other) = delete;

  void Init(int max_size = LEAF_PAGE_SLOT_CNT) {
    SetPageType(IndexPageType::LEAF_PAGE);
    SetSize(0);
    SetMaxSize(max_size);
    next_page_id_ = INVALID_PAGE_ID;
    num_tombstones_ = 0;
  }

  /** Keys of the tombstoned entries, oldest first. */
  auto GetTombstones() const -> std::vector<KeyType> {
    std::vector<KeyType> res;
    res.reserve(num_tombstones_);
    for (size_t i = 0; i < num_tombstones_; i++) {
      res.push_back(key_array_[tombstones_[i]]);
    }
    return res;
  }

  auto GetNextPageId() const -> page_id_t { return next_page_id_; }
  void SetNextPageId(page_id_t next_page_id) { next_page_id_ = next_page_id; }

  /** Physical entry, regardless of tombstones. */
  auto KeyAt(int index) const -> KeyType { return key_array_[index]; }
  auto ValueAt(int index) const -> ValueType { return rid_array_[index]; }
  void SetValueAt(int index, const ValueType &value) { rid_array_[index] = value; }

  // ---- tombstone accessors ----
  auto GetNumTombstones() const -> int { return static_cast<int>(num_tombstones_); }
  auto TombstoneCapacity() const -> int { return static_cast<int>(LEAF_PAGE_TOMB_CNT); }
  auto TombstoneAt(int i) const -> int { return static_cast<int>(tombstones_[i]); }

  auto IsTombstoned(int index) const -> bool {
    for (size_t i = 0; i < num_tombstones_; i++) {
      if (tombstones_[i] == static_cast<size_t>(index)) {
        return true;
      }
    }
    return false;
  }

  /** Number of live (non-tombstoned) entries. */
  auto GetLiveSize() const -> int { return GetSize() - static_cast<int>(num_tombstones_); }

  // ---- lookup ----
  /** First index i with key(i) >= key (binary search over the physical array). */
  auto KeyIndex(const KeyType &key, const KeyComparator &cmp) const -> int {
    int lo = 0;
    int hi = GetSize();
    while (lo < hi) {
      int mid = lo + (hi - lo) / 2;
      if (cmp(key_array_[mid], key) < 0) {
        lo = mid + 1;
      } else {
        hi = mid;
      }
    }
    return lo;
  }

  /** Index of the live entry with this key, or -1. */
  auto FindLive(const KeyType &key, const KeyComparator &cmp) const -> int {
    int i = KeyIndex(key, cmp);
    if (i < GetSize() && cmp(key_array_[i], key) == 0 && !IsTombstoned(i)) {
      return i;
    }
    return -1;
  }

  auto GetValue(const KeyType &key, const KeyComparator &cmp, ValueType *value) const -> bool {
    int i = FindLive(key, cmp);
    if (i < 0) {
      return false;
    }
    *value = rid_array_[i];
    return true;
  }

  // ---- mutation ----
  /** Physically insert at index; shifts tombstone indexes >= index. */
  void InsertAt(int index, const KeyType &key, const ValueType &value) {
    for (int i = GetSize(); i > index; i--) {
      key_array_[i] = key_array_[i - 1];
      rid_array_[i] = rid_array_[i - 1];
    }
    key_array_[index] = key;
    rid_array_[index] = value;
    ChangeSizeBy(1);
    for (size_t t = 0; t < num_tombstones_; t++) {
      if (tombstones_[t] >= static_cast<size_t>(index)) {
        tombstones_[t]++;
      }
    }
  }

  /** Physically remove at index; drops its tombstone (if any) and adjusts the others. */
  void RemoveAt(int index) {
    for (int i = index; i < GetSize() - 1; i++) {
      key_array_[i] = key_array_[i + 1];
      rid_array_[i] = rid_array_[i + 1];
    }
    ChangeSizeBy(-1);
    size_t w = 0;
    for (size_t t = 0; t < num_tombstones_; t++) {
      size_t v = tombstones_[t];
      if (v == static_cast<size_t>(index)) {
        continue;
      }
      if (v > static_cast<size_t>(index)) {
        v--;
      }
      tombstones_[w++] = v;
    }
    num_tombstones_ = w;
  }

  /**
   * Insert a unique key. If the key exists as a tombstoned entry it is revived with the new value.
   * @return false if a live entry with this key already exists.
   * Caller must ensure there is physical room (GetSize() < slot count) for new keys.
   */
  auto Insert(const KeyType &key, const ValueType &value, const KeyComparator &cmp) -> bool {
    int i = KeyIndex(key, cmp);
    if (i < GetSize() && cmp(key_array_[i], key) == 0) {
      if (!IsTombstoned(i)) {
        return false;
      }
      RemoveTombstoneOf(i);
      rid_array_[i] = value;
      return true;
    }
    InsertAt(i, key, value);
    return true;
  }

  /**
   * Delete a key. With tombstones: records the deletion; if the buffer is full the oldest
   * deletion is physically applied first. Without tombstones: physical delete.
   * @return false if no live entry has this key.
   */
  auto Remove(const KeyType &key, const KeyComparator &cmp) -> bool {
    int i = FindLive(key, cmp);
    if (i < 0) {
      return false;
    }
    if (LEAF_PAGE_TOMB_CNT == 0) {
      RemoveAt(i);
      return true;
    }
    AddTombstone(i);
    return true;
  }

  /** Append a tombstone for `index` as the newest; if full, apply the oldest deletion first. */
  void AddTombstone(int index) {
    if (LEAF_PAGE_TOMB_CNT == 0) {
      return;
    }
    if (num_tombstones_ == static_cast<size_t>(LEAF_PAGE_TOMB_CNT)) {
      ApplyOldestTombstone(&index);
    }
    tombstones_[num_tombstones_++] = static_cast<size_t>(index);
  }

  /** Physically remove the oldest tombstoned entry. `adjust` (optional) is an index fixed up for the shift. */
  void ApplyOldestTombstone(int *adjust = nullptr) {
    if (num_tombstones_ == 0) {
      return;
    }
    int oldest = static_cast<int>(tombstones_[0]);
    RemoveAt(oldest);  // also drops tombstone 0 and adjusts the rest
    if (adjust != nullptr && *adjust > oldest) {
      (*adjust)--;
    }
  }

  /** Remove the tombstone for physical `index` only (entry stays, becomes live). */
  void RemoveTombstoneOf(int index) {
    size_t w = 0;
    for (size_t t = 0; t < num_tombstones_; t++) {
      if (tombstones_[t] != static_cast<size_t>(index)) {
        tombstones_[w++] = tombstones_[t];
      }
    }
    num_tombstones_ = w;
  }

  /** Physically apply every pending tombstone (useful before split/merge decisions). */
  void ApplyAllTombstones() {
    while (num_tombstones_ > 0) {
      ApplyOldestTombstone();
    }
  }

  // ---- split / merge / redistribute ----
  /**
   * Split: move the upper half into the (empty) recipient, carrying the tombstones of moved
   * entries (order preserved, indexes rebased). Caller fixes next_page_id_ links.
   */
  void MoveHalfTo(BPlusTreeLeafPage *recipient) {
    int total = GetSize();
    int keep = total / 2;
    for (int i = keep; i < total; i++) {
      recipient->key_array_[i - keep] = key_array_[i];
      recipient->rid_array_[i - keep] = rid_array_[i];
    }
    recipient->SetSize(total - keep);
    recipient->num_tombstones_ = 0;
    size_t w = 0;
    for (size_t t = 0; t < num_tombstones_; t++) {
      if (tombstones_[t] >= static_cast<size_t>(keep)) {
        recipient->tombstones_[recipient->num_tombstones_++] = tombstones_[t] - keep;
      } else {
        tombstones_[w++] = tombstones_[t];
      }
    }
    num_tombstones_ = w;
    SetSize(keep);
  }

  /**
   * Merge: append all entries to recipient (the left sibling) and take over the next pointer.
   * Recipient's tombstones stay older than ours. If the combined tombstones exceed capacity,
   * the oldest are applied physically.
   */
  void MoveAllTo(BPlusTreeLeafPage *recipient) {
    int base = recipient->GetSize();
    for (int i = 0; i < GetSize(); i++) {
      recipient->key_array_[base + i] = key_array_[i];
      recipient->rid_array_[base + i] = rid_array_[i];
    }
    recipient->ChangeSizeBy(GetSize());

    // Our tombstones are newer than the recipient's. Re-base them, and keep them valid
    // if applying the recipient's oldest tombstone shifts the physical array.
    size_t pending[LEAF_PAGE_TOMB_CNT + 1];
    size_t n = num_tombstones_;
    for (size_t t = 0; t < n; t++) {
      pending[t] = tombstones_[t] + base;
    }
    for (size_t k = 0; k < n; k++) {
      if (recipient->num_tombstones_ == static_cast<size_t>(LEAF_PAGE_TOMB_CNT)) {
        size_t oldest = recipient->tombstones_[0];
        recipient->RemoveAt(static_cast<int>(oldest));
        for (size_t j = k; j < n; j++) {
          if (pending[j] > oldest) {
            pending[j]--;
          }
        }
      }
      recipient->tombstones_[recipient->num_tombstones_++] = pending[k];
    }

    recipient->next_page_id_ = next_page_id_;
    SetSize(0);
    num_tombstones_ = 0;
  }

  /** Remove the first entry for redistribution. `tomb` reports whether it was tombstoned. */
  void PopFront(KeyType *key, ValueType *value, bool *tomb) {
    *key = key_array_[0];
    *value = rid_array_[0];
    *tomb = IsTombstoned(0);
    RemoveAt(0);
  }

  void PopBack(KeyType *key, ValueType *value, bool *tomb) {
    int last = GetSize() - 1;
    *key = key_array_[last];
    *value = rid_array_[last];
    *tomb = IsTombstoned(last);
    RemoveAt(last);
  }

  /** Append an entry (carrying its tombstone flag as the newest tombstone). */
  void PushBack(const KeyType &key, const ValueType &value, bool tomb) {
    int idx = GetSize();
    key_array_[idx] = key;
    rid_array_[idx] = value;
    ChangeSizeBy(1);
    if (tomb) {
      AddTombstone(idx);
    }
  }

  void PushFront(const KeyType &key, const ValueType &value, bool tomb) {
    InsertAt(0, key, value);
    if (tomb) {
      AddTombstone(0);
    }
  }

  auto ToString() const -> std::string {
    std::string kstr = "(";
    bool first = true;

    auto tombs = GetTombstones();
    for (size_t i = 0; i < tombs.size(); i++) {
      kstr.append(std::to_string(tombs[i].ToString()));
      if ((i + 1) < tombs.size()) {
        kstr.append(",");
      }
    }

    kstr.append("|");

    for (int i = 0; i < GetSize(); i++) {
      KeyType key = KeyAt(i);
      if (first) {
        first = false;
      } else {
        kstr.append(",");
      }

      kstr.append(std::to_string(key.ToString()));
    }
    kstr.append(")");

    return kstr;
  }


  auto KeyRefAt(int index) const -> const KeyType & { return key_array_[index]; }
  auto ValueRefAt(int index) const -> const ValueType & { return rid_array_[index]; }
 private:
  page_id_t next_page_id_;
  size_t num_tombstones_;
  // Fixed-size tombstone buffer (indexes into key_array_ / rid_array_), oldest first.
  size_t tombstones_[LEAF_PAGE_TOMB_CNT];
  KeyType key_array_[LEAF_PAGE_SLOT_CNT];
  ValueType rid_array_[LEAF_PAGE_SLOT_CNT];
};

}  // namespace bustub