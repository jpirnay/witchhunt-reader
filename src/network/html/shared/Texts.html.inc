<!-- The page's texts in the reader's language. Included in the head of every page but the setup page,
     before the scripts that show texts. How texts are written and translated: docs/i18n.md, "The web
     interface". No tag names in this comment: the minifier would take one for a real tag. -->
<script src="/js/texts.js"></script>
<script>
  // texts.js sets WEB_TEXTS to the texts of the language set on the reader, made from
  // the language's file in src/network/html/texts. It is empty for English and for a language without such a
  // file, and a text missing from it stays as the page has it, in English.
  const TEXTS = window.WEB_TEXTS || { lang: '', texts: {} };
  // For dates and numbers: the page's language, and the browser's own where the page is in English.
  const LOCALE = TEXTS.lang || undefined;
  function fillText(text, values) {
    return text.replace(/\{(\w+)\}/g, (hole, name) => (values && name in values ? values[name] : hole));
  }
  // `english` in the reader's language, its {places} filled from `values`.
  function tl(english, values) { return fillText(TEXTS.texts[english] || english, values); }
  // The same for a number: tln(3, '{n} file', '{n} files'). Filed under the second text, with a form for
  // each of the language's plural categories.
  function tln(n, one, other, values) {
    const forms = TEXTS.texts[other];
    const text = forms ? forms[new Intl.PluralRules(TEXTS.lang).select(n)] || forms.other : n === 1 ? one : other;
    return fillText(text, { n, ...values });
  }
  // The marked elements (data-tl) under `root`: their text and their title, placeholder, label and alt. An
  // element with others inside, such as a sentence with a link, is one text with its tags. Each loses its mark, so
  // that no text is looked up a second time in translation.
  function translateMarked(root) {
    if (!TEXTS.lang) return;
    for (const node of root.querySelectorAll('[data-tl]')) {
      const as = node.children.length ? 'innerHTML' : 'textContent';
      const text = TEXTS.texts[node[as].replace(/\s+/g, ' ').trim()];
      if (text) {
        node[as] = text;
        node.lang = TEXTS.lang;
      }
      for (const name of ['title', 'placeholder', 'aria-label', 'alt']) {
        if (node.hasAttribute(name)) node.setAttribute(name, tl(node.getAttribute(name)));
      }
      node.removeAttribute('data-tl');
    }
  }
  // A page is called one in the reader's language when all its texts are marked (data-tl-page). Until then only the
  // translated elements are, so that a browser still offers to translate the English rest.
  if (TEXTS.lang && document.documentElement.hasAttribute('data-tl-page')) document.documentElement.lang = TEXTS.lang;
  document.addEventListener('DOMContentLoaded', () => {
    translateMarked(document);
    // "Settings - Witch Reader": the page's name, which the navigation bar has too, and the product's.
    document.title = document.title.replace(/^.+(?= - )/, (name) => tl(name));
  });
</script>
