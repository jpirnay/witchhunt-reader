<!-- The navigation bar every page shows. A page includes this where its bar
     goes, and shared/NavLinks.css.inc with its styles; a new page is added here
     once instead of to every page. No tag names in this comment: the minifier
     would take one for a real tag. -->
<nav class="nav-links">
  <a href="/files" data-tl>File Manager</a>
  <a href="/settings" data-tl>Settings</a>
  <a href="/home-screen" data-tl>Home Screen</a>
  <a href="/fonts" data-tl>Font Manager</a>
  <a href="/dictionary" data-tl>Dictionaries</a>
  <a href="/stats" data-tl>Reading Stats</a>
  <a href="/plugins" data-tl>Plugins</a>
  <a href="/systeminfo" data-tl>System Info</a>
  <a href="/diagnostics" data-tl>Diagnostics</a>
</nav>
<script>
  // Highlight the page being shown, in the bar's own language. Runs inline, so before the first
  // paint; the start page at / matches no link.
  {
    const nav = document.currentScript.previousElementSibling;
    translateMarked(nav);
    for (const link of nav.querySelectorAll('a')) {
      if (link.getAttribute('href') === location.pathname) link.classList.add('active');
    }
  }
</script>
