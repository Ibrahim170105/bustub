#pragma once

#include <queue>
#include <string>

#include "storage/page/b_plus_tree_page.h"

namespace bustub {

#define B_PLUS_TREE_INTERNAL_PAGE_TYPE BPlusTreeInternalPage<KeyType, ValueType, KeyComparator>
#define INTERNAL_PAGE_HEADER_SIZE 12
#define INTERNAL_PAGE_SLOT_CNT \
  ((BUSTUB_PAGE_SIZE - INTERNAL_PAGE_HEADER_SIZE) / ((int)(sizeof(KeyType) + sizeof(ValueType))))  // NOLINT

INDEX_TEMPLATE_ARGUMENTS
class BPlusTreeInternalPage : public BPlusTreePage {
 public:
  BPlusTreeInternalPage() = delete;
  BPlusTreeInternalPage(const BPlusTreeInternalPage &other) = delete;

  void Init(int max_size = INTERNAL_PAGE_SLOT_CNT) {
    SetPageType(IndexPageType::INTERNAL_PAGE);
    SetSize(0);
    SetMaxSize(max_size);
  }

  auto KeyAt(int index) const -> KeyType { return key_array_[index]; }

  void SetKeyAt(int index, const KeyType &key) { key_array_[index] = key; }

  /** @return index of the given value, or -1 if absent */
  auto ValueIndex(const ValueType &value) const -> int {
    for (int i = 0; i < GetSize(); i++) {
      if (page_id_array_[i] == value) {
        return i;
      }
    }
    return -1;
  }

  auto ValueAt(int index) const -> ValueType { return page_id_array_[index]; }

  void SetValueAt(int index, const ValueType &value) { page_id_array_[index] = value; }

  /**
   * Binary search. Returns the index of the child whose subtree may contain `key`
   * (last index i >= 0 such that key(i) <= key, ignoring the invalid key 0).
   */
  auto LookupIndex(const KeyType &key, const KeyComparator &cmp) const -> int {
    int lo = 1;
    int hi = GetSize();
    while (lo < hi) {
      int mid = lo + (hi - lo) / 2;
      if (cmp(key_array_[mid], key) <= 0) {
        lo = mid + 1;
      } else {
        hi = mid;
      }
    }
    return lo - 1;
  }

  auto Lookup(const KeyType &key, const KeyComparator &cmp) const -> ValueType {
    return page_id_array_[LookupIndex(key, cmp)];
  }

  /** Insert (key, value) at position `index`, shifting later entries right. */
  void InsertAt(int index, const KeyType &key, const ValueType &value) {
    for (int i = GetSize(); i > index; i--) {
      key_array_[i] = key_array_[i - 1];
      page_id_array_[i] = page_id_array_[i - 1];
    }
    key_array_[index] = key;
    page_id_array_[index] = value;
    ChangeSizeBy(1);
  }

  /** Remove entry at `index`, shifting later entries left. */
  void RemoveAt(int index) {
    for (int i = index; i < GetSize() - 1; i++) {
      key_array_[i] = key_array_[i + 1];
      page_id_array_[i] = page_id_array_[i + 1];
    }
    ChangeSizeBy(-1);
  }

  /** Populate a new root with two children separated by `key`. */
  void PopulateNewRoot(const ValueType &left, const KeyType &key, const ValueType &right) {
    page_id_array_[0] = left;
    key_array_[1] = key;
    page_id_array_[1] = right;
    SetSize(2);
  }

  /**
   * Split: move the upper half into the (empty) recipient. Recipient's key(0) is the key
   * that must be pushed up to the parent.
   */
  void MoveHalfTo(BPlusTreeInternalPage *recipient) {
    int total = GetSize();
    int keep = (total + 1) / 2;
    int j = 0;
    for (int i = keep; i < total; i++, j++) {
      recipient->key_array_[j] = key_array_[i];
      recipient->page_id_array_[j] = page_id_array_[i];
    }
    recipient->SetSize(j);
    SetSize(keep);
  }

  /** Merge: append all entries to recipient (which is the left sibling). middle_key is the parent's separator. */
  void MoveAllTo(BPlusTreeInternalPage *recipient, const KeyType &middle_key) {
    key_array_[0] = middle_key;
    int base = recipient->GetSize();
    for (int i = 0; i < GetSize(); i++) {
      recipient->key_array_[base + i] = key_array_[i];
      recipient->page_id_array_[base + i] = page_id_array_[i];
    }
    recipient->ChangeSizeBy(GetSize());
    SetSize(0);
  }

  auto ToString() const -> std::string {
    std::string kstr = "(";
    bool first = true;

    // First key of internal page is always invalid
    for (int i = 1; i < GetSize(); i++) {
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
    /** Insert (key, value) at `index` into a FULL page and split the result evenly into `recipient`.
   *  recipient->KeyAt(0) is the key to push up. */
  void InsertAndSplit(int index, const KeyType &key, const ValueType &value, BPlusTreeInternalPage *recipient) {
    KeyType tk[INTERNAL_PAGE_SLOT_CNT + 1];
    ValueType tv[INTERNAL_PAGE_SLOT_CNT + 1];
    int n = GetSize();
    for (int i = 0, j = 0; j <= n; j++) {
      if (j == index) {
        tk[j] = key;
        tv[j] = value;
      } else {
        tk[j] = key_array_[i];
        tv[j] = page_id_array_[i];
        i++;
      }
    }
    int total = n + 1;
    int keep = (total + 1) / 2;
    for (int i = 0; i < keep; i++) {
      key_array_[i] = tk[i];
      page_id_array_[i] = tv[i];
    }
    int j = 0;
    for (int i = keep; i < total; i++, j++) {
      recipient->key_array_[j] = tk[i];
      recipient->page_id_array_[j] = tv[i];
    }
    recipient->SetSize(j);
    SetSize(keep);
  }
 private:
  KeyType key_array_[INTERNAL_PAGE_SLOT_CNT];
  ValueType page_id_array_[INTERNAL_PAGE_SLOT_CNT];
};

}  // namespace bustub