# A JPEG cover without its end mark is not shown

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** Some programs leave out the two bytes that end a JPEG (`FF D9`). As a cover, such a file is not shown when the
book holds it compressed: the tile on Home and in the Library stays without a picture. One the book holds uncompressed
shows there, but not on the sleep screen, and the sleep screen and Book Info copy it out of the book again at each
visit. Other programs show both. Neither keeps Home or the Library busy any more (#1452).

**Why it matters.** The picture is whole, only its end mark is missing. How many books have such a cover is not known.

**Where.** `tjpgBmpInput()` in `lib/JpegToBmpConverter/JpegToBmpConverter.cpp` answers the end of the file with nothing,
and the decoder, which reads ahead, fails on its last blocks.

**Tried.** Pictures in the text had the same fault and are mended (`0f00f47c8`): `tjpgInput()` in
`JpegToFramebufferConverter.cpp` hands out the end mark once at the end of the file. A file that is cut inside its data
still fails there, and a card error is still told apart from it.

**Next step.** The same in `tjpgBmpInput()`, for the whole conversion and for `JpegThumbSession`, with the fixture
`thin_lines_gray_noeoi.jpg`. Mind that a cover stored uncompressed is read inside the EPUB, where the end of the picture
is not the end of the file. A progressive JPEG goes another way: see [A cut or corrupt progressive JPEG draws a
placeholder](cut-or-corrupt-progressive-jpeg-draws-a-placeholder.md).
