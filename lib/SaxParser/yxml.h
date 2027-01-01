/* Copyright (c) 2013-2014 Yoran Heling

  Permission is hereby granted, free of charge, to any person obtaining
  a copy of this software and associated documentation files (the
  "Software"), to deal in the Software without restriction, including
  without limitation the rights to use, copy, modify, merge, publish,
  distribute, sublicense, and/or sell copies of the Software, and to
  permit persons to whom the Software is furnished to do so, subject to
  the following conditions:

  The above copyright notice and this permission notice shall be included
  in all copies or substantial portions of the Software.

  THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
  EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
  MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
  IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY
  CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
  TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
  SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
*/

#ifndef YXML_H
#define YXML_H

#include <stddef.h>
#include <stdint.h>

#if defined(_MSC_VER) && !defined(__cplusplus) && !defined(inline)
#define inline __inline
#endif

/* Full API documentation for this library can be found in the "yxml.md" file
 * in the yxml git repository, or online at http://dev.yorhel.nl/yxml/man */

typedef enum {
  YXML_EEOF = -5,     /* Unexpected EOF                             */
  YXML_EREF = -4,     /* Invalid character or entity reference (&whatever;) */
  YXML_ECLOSE = -3,   /* Close tag does not match open tag (<Tag> .. </OtherTag>) */
  YXML_ESTACK = -2,   /* Stack overflow (too deeply nested tags or too long element/attribute name) */
  YXML_ESYN = -1,     /* Syntax error (unexpected byte)             */
  YXML_OK = 0,        /* Character consumed, no new token present   */
  YXML_ELEMSTART = 1, /* Start of an element:   '<Tag ..'           */
  YXML_CONTENT = 2,   /* Element content                            */
  YXML_ELEMEND = 3,   /* End of an element:     '.. />' or '</Tag>' */
  YXML_ATTRSTART = 4, /* Attribute:             'Name=..'           */
  YXML_ATTRVAL = 5,   /* Attribute value                            */
  YXML_ATTREND = 6,   /* End of attribute       '.."'               */
  YXML_PISTART = 7,   /* Start of a processing instruction          */
  YXML_PICONTENT = 8, /* Content of a PI                            */
  YXML_PIEND = 9,     /* End of a processing instruction            */
  YXML_STRAYEND = 10  /* Witch Reader addition, only after yxml_mend(): an end tag that is not the open element's.
                         Nothing was closed. Its name is at x->attr until the next token. */
} yxml_ret_t;

/* When, exactly, are tokens returned?
 *
 * <TagName
 *   '>' ELEMSTART
 *   '/' ELEMSTART, '>' ELEMEND
 *   ' ' ELEMSTART
 *     '>'
 *     '/', '>' ELEMEND
 *     Attr
 *       '=' ATTRSTART
 *         "X ATTRVAL
 *           'Y'  ATTRVAL
 *             'Z'  ATTRVAL
 *               '"' ATTREND
 *                 '>'
 *                 '/', '>' ELEMEND
 *
 * </TagName
 *   '>' ELEMEND
 */

typedef struct {
  /* PUBLIC (read-only) */

  /* Name of the current element, zero-length if not in any element. Changed
   * after YXML_ELEMSTART. The pointer will remain valid up to and including
   * the next non-YXML_ATTR* token, the pointed-to buffer will remain valid
   * up to and including the YXML_ELEMEND for the corresponding element. */
  char* elem;

  /* The last read character(s) of an attribute value (YXML_ATTRVAL), element
   * data (YXML_CONTENT), or processing instruction (YXML_PICONTENT). Changed
   * after one of the respective YXML_ values is returned, and only valid
   * until the next yxml_parse() call. Usually, this string only consists of
   * a single byte, but multiple bytes are returned in the following cases:
   * - "<?SomePI ?x ?>": The two characters "?x"
   * - "<![CDATA[ ]x ]]>": The two characters "]x"
   * - "<![CDATA[ ]]x ]]>": The three characters "]]x"
   * - "&#N;" and "&#xN;", where dec(n) > 127. The referenced Unicode
   *   character is then encoded in multiple UTF-8 bytes.
   */
  char data[8];

  /* Name of the current attribute. Changed after YXML_ATTRSTART, valid up to
   * and including the next YXML_ATTREND. */
  char* attr;

  /* Name/target of the current processing instruction, zero-length if not in
   * a PI. Changed after YXML_PISTART, valid up to (but excluding)
   * the next YXML_PIEND. */
  char* pi;

  /* Line number, byte offset within that line, and total bytes read. These
   * values refer to the position _after_ the last byte given to
   * yxml_parse(). These are useful for debugging and error reporting. */
  uint64_t byte;
  uint64_t total;
  uint32_t line;

  /* PRIVATE */
  int state;
  unsigned char* stack; /* Stack of element names + attribute/PI name, separated by \0. Also starts with a \0. */
  size_t stacksize, stacklen;
  unsigned reflen;
  unsigned quote;
  int nextstate; /* Used for '@' state remembering and for the "string" consuming state */
  unsigned ignore;
  unsigned char* string;
  unsigned foldcase; /* Witch Reader addition: see yxml_foldcase() */
} yxml_t;

#ifdef __cplusplus
extern "C" {
#endif

void yxml_init(yxml_t*, void*, size_t);

/* Witch Reader addition: read an HTML document's markup in either case, as HTML has it. Element and attribute names are
 * reported in small letters, an end tag closes its element whatever the case of either, and <!doctype> is read like
 * <!DOCTYPE>. Values and text keep their bytes. Call it right after yxml_init(), which turns it off. */
void yxml_foldcase(yxml_t*);

yxml_ret_t yxml_parse(yxml_t*, int);

/* May be called after the last character has been given to yxml_parse().
 * Returns YXML_OK if the XML document is valid, YXML_EEOF otherwise.  Using
 * this function isn't really necessary, but can be used to detect documents
 * that don't end correctly. In particular, an error is returned when the XML
 * document did not contain a (complete) root element, or when the document
 * ended while in a comment or processing instruction. */
yxml_ret_t yxml_eof(yxml_t*);

/* Witch Reader addition (see yxml.c): take a run of plain element content or attribute-value bytes at once. Returns
 * how many bytes of s it took; each would have been one yxml_parse() call returning a one-byte YXML_CONTENT
 * (YXML_ATTRVAL) with that byte in data[]. */
size_t yxml_contentrun(yxml_t*, const unsigned char* s, size_t n);
size_t yxml_attrvalrun(yxml_t*, const unsigned char* s, size_t n);
/* Witch Reader addition: what the next byte would belong to. */
typedef enum {
  YXML_INCONTENT, /* the text of an element */
  YXML_INATTRVAL, /* an attribute's value */
  YXML_INLITERAL, /* a comment, a CDATA section, a processing instruction or a DOCTYPE: '&' is a byte like any other */
  YXML_INMARKUP   /* a tag outside its values, or outside the root element */
} yxml_place_t;
yxml_place_t yxml_place(const yxml_t*);

/* The rest of an element or attribute name; each byte would have been a yxml_parse() call returning YXML_OK. */
size_t yxml_namerun(yxml_t*, const unsigned char* s, size_t n);
/* Whether the parser stands in a start tag, behind the element's name and before its '>'. */
int yxml_instarttag(const yxml_t*);

/* Witch Reader addition (see yxml.c): reading on past an error of the markup. To be asked when yxml_parse(x, ch)
 * answered YXML_ESYN or YXML_ECLOSE, before any other call: it says what ch means there, and leaves the parser where it
 * goes on. *before is what to give to yxml_parse() first, none of which is an error, or "". Nothing of it runs in a
 * document without an error. */
typedef enum {
  YXML_MEND_NONE,  /* nothing: the error stands */
  YXML_MEND_DROP,  /* ch is dealt with */
  YXML_MEND_AGAIN, /* give *before, and ch once more */
  YXML_MEND_TEXT,  /* the '<' read last begins no tag: it is text, like the name behind it, which is *before and not to
                      be given as it is (yxml_foldcase()), the '/' behind that, if there was one, and ch */
  YXML_MEND_TAG,   /* a '<' inside a start tag, with ch, begins the next tag: give *before, and this one ends. Inside a
                      quoted value it can be that, or else the value goes on with *before and ch */
  YXML_MEND_SLASH  /* ch is the '>' behind an unquoted value that took the '/' before it: give *before, then a '/' if
                      that closes the element, then ch once more */
} yxml_mend_t;
yxml_mend_t yxml_mend(yxml_t*, int ch, yxml_ret_t error, const char** before);
/* Whether ch, a '&' or a '>', tells what was read last: a '<', or the '=' behind an attribute's name.
 * yxml_mend(x, ch, YXML_ESYN) settles it where ch is not to be given next. */
int yxml_unsettled(const yxml_t*, int ch);
/* Whether the parser stands directly behind the closing quote of an attribute's value. */
int yxml_behindvalue(const yxml_t*);
/* Whether the parser passes over something that is no markup, up to its '>'. */
int yxml_skips(const yxml_t*);
/* Ends the open element, as its end tag would. */
void yxml_endelem(yxml_t*);
/* Both directly behind YXML_ELEMSTART. The first ends the element around the one that begins, as its end tag before it
 * would have; there must be one. The second puts an element `name` around it, and answers 0 where that does not fit. */
void yxml_endouter(yxml_t*);
int yxml_putouter(yxml_t*, const char* name);
/* The name of the element around the one whose name is given (x->elem, or what this returned); "" around the root. */
const char* yxml_outer(const yxml_t*, const char* name);

#ifdef __cplusplus
}
#endif

/* Returns the length of the element name (x->elem), attribute name (x->attr),
 * or PI name (x->pi). This function should ONLY be used directly after the
 * YXML_ELEMSTART, YXML_ATTRSTART or YXML_PISTART (respectively) tokens have
 * been returned by yxml_parse(), calling this at any other time may not give
 * the correct results. This function should also NOT be used on strings other
 * than x->elem, x->attr or x->pi. */
static inline size_t yxml_symlen(yxml_t* x, const char* s) {
  return (x->stack + x->stacklen) - (const unsigned char*)s;
}

#endif

/* vim: set noet sw=4 ts=4: */
