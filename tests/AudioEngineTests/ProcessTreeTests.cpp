#include "TestHarness.h"
#include "Discovery/ProcessTree.h"

using namespace wavebridge;

TEST(ProcessTree, DetectsAncestorAndDescendantOverlap) {
    ProcessTree tree;
    tree.setEntries({
        {100, 1, L"chrome.exe", L"C:\\chrome.exe", L"Chrome"},
        {200, 100, L"chrome.exe", L"C:\\chrome.exe", L"Chrome"},
        {300, 200, L"helper.exe", L"C:\\helper.exe", L"Helper"},
        {400, 1, L"spotify.exe", L"C:\\spotify.exe", L"Spotify"},
    });

    std::unordered_set<uint32_t> selected{100};
    EXPECT_FALSE(tree.wouldOverlapSelection(100, selected)); // itself is fine
    EXPECT_TRUE(tree.wouldOverlapSelection(200, selected));  // child of 100
    EXPECT_TRUE(tree.wouldOverlapSelection(300, selected));  // grandchild of 100
    EXPECT_FALSE(tree.wouldOverlapSelection(400, selected)); // unrelated

    // Selecting child first then checking parent
    std::unordered_set<uint32_t> childSelected{300};
    EXPECT_TRUE(tree.wouldOverlapSelection(100, childSelected));
    EXPECT_TRUE(tree.wouldOverlapSelection(200, childSelected));
    EXPECT_FALSE(tree.wouldOverlapSelection(400, childSelected));
}

TEST(ProcessTree, DeriveDisplayNameStripsExtensionAndCapitalizes) {
    EXPECT_EQ(ProcessTree::deriveDisplayName(L"C:\\Program Files\\Google\\chrome.exe", L"chrome.exe"),
              std::wstring(L"Chrome"));
    EXPECT_EQ(ProcessTree::deriveDisplayName(L"C:\\Apps\\Spotify.exe", L""),
              std::wstring(L"Spotify"));
}
