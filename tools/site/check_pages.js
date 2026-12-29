// Usage: node tools/site/check_pages.js <built site> <page folder> ...   ("." is the start page)
// Opens each page 1360 and 390 pixels wide and reports sideways scrolling, console errors and missing files.
const { chromium } = require('playwright'), path = require('path');
(async () => {
  const [site, ...pages] = process.argv.slice(2);
  const browser = await chromium.launch(); let bad = 0;
  for (const width of [1360, 390]) {
    for (const p of pages) {
      const page = await browser.newPage({ viewport: { width, height: 900 } }), found = [];
      page.on('pageerror', e => found.push(e.message));
      page.on('console', m => { if (m.type() === 'error') found.push(m.text()); });
      page.on('requestfailed', r => found.push(`cannot load ${r.url()}`));
      await page.goto('file://' + path.resolve(site, p, 'index.html'));
      const wide = await page.evaluate(() => document.documentElement.scrollWidth - innerWidth);
      if (wide > 0) found.push(`${wide}px wider than the window`);
      if (found.length) { bad++; console.log(`${p} at ${width}px\n  ` + found.join('\n  ')); }
      await page.close();
    }
  }
  await browser.close(); process.exit(bad ? 1 : 0);
})();
