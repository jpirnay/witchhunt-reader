#include "OpdsLoan.h"

#include <BookKey.h>
#include <FileReplace.h>
#include <HalStorage.h>
#include <Logging.h>

namespace {

void removeKey(const std::string& bookPath) {
  const std::string key = bookkey::keyPath(bookPath);
  if (Storage.exists(key.c_str())) Storage.remove(key.c_str());
}

}  // namespace

std::string keepOpdsLoan(const OpdsLoan& loan) {
  // The book first: refused here, each file still has its own key beside it.
  if (loan.older.empty() || !FileReplace::replace(loan.path.c_str(), loan.older.c_str())) return loan.path;
  if (FileReplace::replaceOwn(bookkey::keyPath(loan.path).c_str(), bookkey::keyPath(loan.older).c_str())) {
    return loan.older;
  }
  // The earlier loan's key opens nothing of this file.
  LOG_ERR("OPDS", "The key of %s could not follow it", loan.older.c_str());
  removeKey(loan.older);
  removeKey(loan.path);
  return {};
}

bool dropOpdsLoan(const OpdsLoan& loan, const bool neverOpens) {
  if (loan.older.empty() && !neverOpens) return true;
  Storage.remove(loan.path.c_str());
  removeKey(loan.path);
  return false;
}
