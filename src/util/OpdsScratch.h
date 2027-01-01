#pragma once

// The scratch files of the catalog browser: the page on screen, the way back from it, the cover of a book.
//
// In a folder of their own below /.crosspoint, where a write is no change to the card's content
// (HalStorage::noteContentChange): up to 2.60 they lay at the card's root, and every visit to a catalog had the library
// indexed again. The folder is named as a book's is, so that the storage layer holds it open and finds its files
// without a walk through /.crosspoint (HeldFolder, lib/hal/HalStorage.cpp).
namespace OpdsScratch {

inline constexpr char kFolder[] = "/.crosspoint/opds_0";
inline constexpr char kPage[] = "/.crosspoint/opds_0/page.dat";       // OpdsEntryList
inline constexpr char kPageIndex[] = "/.crosspoint/opds_0/page.idx";  // OpdsEntryList, while a page arrives
inline constexpr char kFeed[] = "/.crosspoint/opds_0/feed.tmp";       // staged HTTP feed body before parsing
inline constexpr char kWayBack[] = "/.crosspoint/opds_0/back.dat";    // OpdsWayBack
inline constexpr char kCoverJpg[] = "/.crosspoint/opds_0/cover.jpg";  // as downloaded
inline constexpr char kCoverBmp[] = "/.crosspoint/opds_0/cover.bmp";  // as the book detail draws it

inline constexpr const char* kFiles[] = {kPage, kPageIndex, kFeed, kWayBack, kCoverJpg, kCoverBmp};

// Before the browser writes any of them: makes the folder, and removes what a power cut or a crash left.
void prepare();
// When it closes. The folder stays.
void clear();

}  // namespace OpdsScratch
