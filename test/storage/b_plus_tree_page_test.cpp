#include <cstring>
#include "gtest/gtest.h"
#include "storage/index/generic_key.h"
#include "storage/page/b_plus_tree_internal_page.h"
#include "storage/page/b_plus_tree_leaf_page.h"
#include "test_util.h"  // NOLINT

namespace bustub {

using Key = GenericKey<8>;
using Cmp = GenericComparator<8>;
using Leaf3 = BPlusTreeLeafPage<Key, RID, Cmp, 3>;
using Internal = BPlusTreeInternalPage<Key, page_id_t, Cmp>;

static Key K(int64_t v) {
  Key k;
  k.SetFromInteger(v);
  return k;
}

TEST(BPlusTreePageTest, LeafTombstones) {
  auto schema = ParseCreateStatement("a bigint");
  Cmp cmp(schema.get());
  alignas(8) char buf[BUSTUB_PAGE_SIZE];
  std::memset(buf, 0, sizeof(buf));
  auto *leaf = reinterpret_cast<Leaf3 *>(buf);
  leaf->Init(100);

  for (int i = 1; i <= 6; i++) {
    ASSERT_TRUE(leaf->Insert(K(i), RID(i, i), cmp));
  }
  EXPECT_FALSE(leaf->Insert(K(3), RID(9, 9), cmp));  // unique keys

  leaf->Remove(K(1), cmp);
  leaf->Remove(K(2), cmp);
  leaf->Remove(K(3), cmp);
  EXPECT_EQ(leaf->GetSize(), 6);
  auto t = leaf->GetTombstones();
  ASSERT_EQ(t.size(), 3U);
  EXPECT_EQ(t[0].ToString(), 1);  // oldest first
  EXPECT_EQ(t[2].ToString(), 3);
  EXPECT_EQ(leaf->KeyAt(0).ToString(), 1);  // KeyAt ignores tombstones

  RID r;
  EXPECT_FALSE(leaf->GetValue(K(1), cmp, &r));
  EXPECT_TRUE(leaf->GetValue(K(5), cmp, &r));

  // 4th delete evicts the oldest (key 1) physically.
  leaf->Remove(K(4), cmp);
  EXPECT_EQ(leaf->GetSize(), 5);
  EXPECT_EQ(leaf->KeyAt(0).ToString(), 2);
  t = leaf->GetTombstones();
  ASSERT_EQ(t.size(), 3U);
  EXPECT_EQ(t[0].ToString(), 2);
  EXPECT_EQ(t[2].ToString(), 4);

  // Re-inserting a tombstoned key revives it.
  EXPECT_TRUE(leaf->Insert(K(2), RID(7, 7), cmp));
  EXPECT_EQ(leaf->GetTombstones().size(), 2U);
  EXPECT_TRUE(leaf->GetValue(K(2), cmp, &r));
}

TEST(BPlusTreePageTest, LeafSplitMerge) {
  auto schema = ParseCreateStatement("a bigint");
  Cmp cmp(schema.get());
  alignas(8) char b1[BUSTUB_PAGE_SIZE], b2[BUSTUB_PAGE_SIZE];
  auto *a = reinterpret_cast<Leaf3 *>(b1);
  auto *b = reinterpret_cast<Leaf3 *>(b2);
  a->Init(100);
  b->Init(100);
  for (int i = 1; i <= 8; i++) {
    a->Insert(K(i), RID(i, i), cmp);
  }
  a->Remove(K(2), cmp);
  a->Remove(K(7), cmp);

  a->MoveHalfTo(b);
  EXPECT_EQ(a->GetSize(), 4);
  EXPECT_EQ(b->GetSize(), 4);
  ASSERT_EQ(a->GetTombstones().size(), 1U);
  EXPECT_EQ(a->GetTombstones()[0].ToString(), 2);
  ASSERT_EQ(b->GetTombstones().size(), 1U);
  EXPECT_EQ(b->GetTombstones()[0].ToString(), 7);

  b->MoveAllTo(a);  // merge back; recipient's tombstones stay older
  EXPECT_EQ(a->GetSize(), 8);
  auto t = a->GetTombstones();
  ASSERT_EQ(t.size(), 2U);
  EXPECT_EQ(t[0].ToString(), 2);
  EXPECT_EQ(t[1].ToString(), 7);
}

TEST(BPlusTreePageTest, InternalLookupSplit) {
  auto schema = ParseCreateStatement("a bigint");
  Cmp cmp(schema.get());
  alignas(8) char b1[BUSTUB_PAGE_SIZE], b2[BUSTUB_PAGE_SIZE];
  auto *p = reinterpret_cast<Internal *>(b1);
  auto *q = reinterpret_cast<Internal *>(b2);
  p->Init(100);
  q->Init(100);
  p->PopulateNewRoot(100, K(10), 101);
  p->InsertAt(2, K(20), 102);
  p->InsertAt(3, K(30), 103);

  EXPECT_EQ(p->Lookup(K(5), cmp), 100);
  EXPECT_EQ(p->Lookup(K(10), cmp), 101);
  EXPECT_EQ(p->Lookup(K(25), cmp), 102);
  EXPECT_EQ(p->Lookup(K(99), cmp), 103);
  EXPECT_EQ(p->ValueIndex(102), 2);

  p->MoveHalfTo(q);
  EXPECT_EQ(p->GetSize() + q->GetSize(), 4);
  EXPECT_EQ(q->KeyAt(0).ToString(), 20);  // key to push up
}

}  // namespace bustub