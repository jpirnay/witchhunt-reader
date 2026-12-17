#include "KOReaderFailureText.h"

#include <I18n.h>

namespace {

const char* failureLabel(const KOReaderSyncClient::Error error) {
  switch (error) {
    case KOReaderSyncClient::NO_CREDENTIALS:
      return tr(STR_NO_CREDENTIALS_MSG);
    case KOReaderSyncClient::NETWORK_ERROR:
      return tr(STR_CONNECTION_FAILED);
    case KOReaderSyncClient::AUTH_FAILED:
      return tr(STR_AUTH_FAILED);
    case KOReaderSyncClient::NOT_FOUND:
      return tr(STR_NO_REMOTE_MSG);
    case KOReaderSyncClient::USER_EXISTS:
      return tr(STR_USERNAME_TAKEN);
    case KOReaderSyncClient::REGISTRATION_DISABLED:
      return tr(STR_REGISTRATION_DISABLED);
    case KOReaderSyncClient::REDIRECT_ERROR:
    case KOReaderSyncClient::INVALID_RESPONSE:
      return tr(STR_CHECK_SERVER_URL);
    case KOReaderSyncClient::OK:
    case KOReaderSyncClient::SERVER_ERROR:
    case KOReaderSyncClient::JSON_ERROR:
      break;
  }
  return tr(STR_SERVER_ERROR);
}

}  // namespace

std::string koreaderFailureText(const KOReaderSyncClient::Error error) {
  std::string text = failureLabel(error);
  const char* detail = KOReaderSyncClient::lastFailureDetail();
  if (detail && detail[0]) {
    text += " — ";
    text += detail;
  }
  return text;
}
