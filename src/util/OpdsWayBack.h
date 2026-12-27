#pragma once

#include <cstdint>
#include <string>

// The addresses of the catalog pages left on the way to the one on screen, on the card: "Next page" is a step like any
// other, so how many there are is the catalog's to say and the reader's.
//
// One file (OpdsScratch::kWayBack): each address, then its length in four bytes, so that the last one is found from the
// end. What a step back leaves behind the end is written over by the next step.
class OpdsWayBack {
 public:
  void clear() { end_ = 0; }
  bool empty() const { return end_ == 0; }
  // A page is left. False, and the way back as it was, when the card does not take its address.
  bool push(const std::string& address);
  // Back to the page left last. False when the card does not give its address: `address` is empty then, the catalog's
  // first page, and so is the way back from it.
  bool pop(std::string& address);

 private:
  bool readLast(std::string& address);

  uint32_t end_ = 0;  // bytes of the file in use
};
