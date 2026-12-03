#pragma once

#include <cstddef>
#include <cstdint>

// What a page start carries: Markdown's, zero for TXT.
struct LinePageState {
  uint8_t inCodeBlock = 0;  // 1: the page starts inside a fenced code block
  uint32_t table = 0;       // MdReaderActivity::TableContext::pack(); 0: no table open
  bool operator==(const LinePageState&) const = default;
};

// What the line readers (TXT, Markdown) give the index build: one page laid out at a time.
class LinePager {
 public:
  enum class Layout : uint8_t {
    Page,    // a page was laid out: nextOffset and end are set
    End,     // no page at `offset`: the end of the file, or only text that lays out to no lines (TXT's blank tail)
    Failed,  // the page could not be laid out: a read error or a failed allocation
  };

  virtual ~LinePager() = default;
  // Lays out the page at `offset`, starting in `start`.
  virtual Layout layoutIndexPage(size_t offset, const LinePageState& start, size_t& nextOffset, LinePageState& end) = 0;
  // A page starts at `offset` in `start`: page 0 first, then every page the build reaches.
  virtual void addIndexPage(size_t offset, const LinePageState& start) = 0;
};

// The page-index loop of the line readers as a resumable step: each call lays out pages until its time budget is
// spent, and the next call continues where the cursor stands.
class LineIndexBuild {
 public:
  // Failed: a page could not be laid out, or one did not move the cursor. The pages before it stand, but the index
  // stops short of the file, so it must not be saved as the book's.
  enum class Status : uint8_t { Building, Complete, Failed };

  explicit LineIndexBuild(size_t fileSize) : fileSize_(fileSize) {}

  Status step(LinePager& pager, uint32_t budgetMs);
  bool complete() const { return status_ == Status::Complete; }
  bool failed() const { return status_ == Status::Failed; }
  size_t cursor() const { return cursor_; }  // where the next page starts: the bytes laid out
  size_t pagesLaidOut() const { return laidOut_; }
  uint32_t steps() const { return steps_; }  // calls of step() that ran

 private:
  size_t fileSize_;
  size_t cursor_ = 0;
  size_t laidOut_ = 0;
  uint32_t steps_ = 0;
  LinePageState state_;
  bool started_ = false;
  Status status_ = Status::Building;
};
