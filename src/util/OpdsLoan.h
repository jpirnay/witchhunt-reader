#pragma once

#include <string>

// A library loan that was downloaded but is not unlocked yet. It lies under a free name, and an earlier loan of the
// same book stays beside it as it was until the new one opens: that one may still be good, and the unlock can fail or
// be cancelled.
struct OpdsLoan {
  std::string path;
  std::string older;  // the earlier loan whose place it is to take (opdsOlderCopy()); empty when there is none
};

// The loan is unlocked, its key beside it: both take the place of the earlier one. Where the loan is now, which is its
// own name still when the card does not let go of the earlier file; both loans are whole then. Empty when the book
// moved and its key could not: it is saved but not unlocked.
std::string keepOpdsLoan(const OpdsLoan& loan);

// The loan was not unlocked. Beside an earlier one it goes, and so does one nobody can open (`neverOpens`); a first
// loan stays, locked. True when it stayed.
bool dropOpdsLoan(const OpdsLoan& loan, bool neverOpens);
