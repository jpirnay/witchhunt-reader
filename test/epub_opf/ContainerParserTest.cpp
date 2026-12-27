// Which package document of a book META-INF/container.xml names. The web pages choose by the same rule
// (epubPackagePath() in src/network/html/shared/EpubFiles.js.inc).
#include <gtest/gtest.h>

#include <string>

#include "../../lib/Epub/Epub/parsers/ContainerParser.h"

namespace {

constexpr char kPackage[] = " media-type=\"application/oebps-package+xml\"";
constexpr char kPdf[] = " media-type=\"application/pdf\"";

std::string rootfile(const std::string& path, const std::string& mediaType) {
  return "<rootfile full-path=\"" + path + "\"" + mediaType + "/>";
}

std::string packageOf(const std::string& rootfiles) {
  const std::string xml =
      "<?xml version=\"1.0\"?>\n<container version=\"1.0\" "
      "xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\"><rootfiles>" +
      rootfiles + "</rootfiles></container>\n";
  ContainerParser parser(xml.size());
  EXPECT_TRUE(parser.setup());
  EXPECT_EQ(xml.size(), parser.write(reinterpret_cast<const uint8_t*>(xml.data()), xml.size()));
  return parser.fullPath;
}

}  // namespace

// EPUB Reading Systems 3.3, 4.1.3: by default the package document of the first rootfile.
TEST(ContainerParser, TheFirstOfSeveralPackageDocumentsIsTaken) {
  EXPECT_EQ("text.opf", packageOf(rootfile("text.opf", kPackage) + rootfile("fixed.opf", kPackage)));
}

// OCF 2.0.1, 3.5.1 lets a book name a rendition of another kind, a PDF say.
TEST(ContainerParser, ARenditionOfAnotherKindIsPassedOver) {
  EXPECT_EQ("text.opf", packageOf(rootfile("book.pdf", kPdf) + rootfile("text.opf", kPackage)));
  EXPECT_EQ("text.opf", packageOf(rootfile("text.opf", kPackage) + rootfile("book.pdf", kPdf)));
}

TEST(ContainerParser, WithoutAMediaTypeTheFirstIsTaken) {
  EXPECT_EQ("text.opf", packageOf(rootfile("text.opf", "") + rootfile("fixed.opf", "")));
  EXPECT_EQ("fixed.opf", packageOf(rootfile("text.opf", "") + rootfile("fixed.opf", kPackage)));
}

TEST(ContainerParser, WithoutARootfileThereIsNone) {
  EXPECT_EQ("", packageOf(""));
  EXPECT_EQ("", packageOf("<rootfile media-type=\"application/oebps-package+xml\"/>"));
}
