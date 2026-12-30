#include "PackOffer.h"

#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <cstdio>
#include <string>

#include "CrossPointState.h"
#include "HyphenationPacks.h"
#include "LanguageNames.h"
#include "ReadingFontScript.h"
#include "UiLanguagePacks.h"
#include "activities/Activity.h"
#include "activities/util/ConfirmationActivity.h"

namespace PackOffer {

namespace {

const char* nameOf(const Offer& offer, const Name name) {
  switch (name) {
    case Name::None:
      return "";
    case Name::InterfaceLanguage:
      return I18N.getLanguageName(I18N.getLanguage());
    case Name::Font:
      return offer.font;
    case Name::Hyphenation:
      return LanguageNames::languageName(offer.hyphenation);
  }
  return "";
}

ConfirmationActivity::Question question(const Offer& offer) {
  const Wording wording = wordingOf(offer);
  ConfirmationActivity::Question question;
  question.headline = wording.headline == Name::None ? tr(STR_HYPHENATION) : nameOf(offer, wording.headline);
  char message[kMessageBytes];
  snprintf(message, sizeof(message), I18N.get(wording.text), nameOf(offer, wording.first),
           nameOf(offer, wording.second));
  question.message = message;
  question.cancelLabel = StrId::STR_NO;
  question.acceptLabel = StrId::STR_DOWNLOAD;
  return question;
}

void decline(const Offer& offer) {
  if (offer.language[0] != '\0') {
    char key[3];
    HyphenationPacks::declineOffer(UiLanguagePacks::languageDeclineKey(offer.language, key));
  }
  if (offer.hyphenation[0] != '\0') HyphenationPacks::declineOffer(offer.hyphenation);
  if (offer.interfacePack[0] != '\0') HyphenationPacks::declineOffer(offer.interfaceLanguage);
  if (!offer.noDeclinesFont()) return;
  const std::string script = ReadingFontScript::of(offer.font);
  if (ReadingFontScript::listed(APP_STATE.fontOffersDeclined, script)) return;
  ReadingFontScript::add(APP_STATE.fontOffersDeclined, script);
  APP_STATE.saveToFile();
}

}  // namespace

bool ask(Activity& host, GfxRenderer& renderer, MappedInputManager& mappedInput, const Offer& offer,
         const FontDownloadActivity::ReturnTo returnTo, void (*const carryOn)(Activity& host)) {
  auto confirmation = makeUniqueNoThrow<ConfirmationActivity>(renderer, mappedInput, question(offer));
  if (!confirmation) {
    // Not handed on: a question left with Back is stored as a No, for good.
    LOG_ERR("OFR", "OOM: pack offer (%zu bytes)", sizeof(ConfirmationActivity));
    return false;
  }
  host.startActivityForResult(std::move(confirmation), [&host, &renderer, &mappedInput, offer, returnTo,
                                                        carryOn](const ActivityResult& result) {
    if (result.isCancelled) {
      decline(offer);
      carryOn(host);
      return;
    }
    FontDownloadActivity::Wanted wanted;
    snprintf(wanted.language, sizeof(wanted.language), "%s", offer.language);
    snprintf(wanted.pack, sizeof(wanted.pack), "%s", offer.hyphenation);
    snprintf(wanted.interfacePack, sizeof(wanted.interfacePack), "%s", offer.interfacePack);
    snprintf(wanted.font, sizeof(wanted.font), "%s", offer.font);
    // In the asking screen's place, not over it: the download's TLS session needs the heap that screen holds.
    auto download = std::make_unique<FontDownloadActivity>(renderer, mappedInput, wanted, returnTo);
    if (!activityManager.replaceActivity(std::move(download))) carryOn(host);
  });
  return true;
}

}  // namespace PackOffer
