// Usage: node tools/check_figures.js <folder for PNGs> a.svg b.svg ...
// Renders each figure to a PNG (look at it!) and reports text that leaves the figure or overlaps other text.
const { chromium } = require('playwright'), path = require('path');
(async () => {
  const [out, ...files] = process.argv.slice(2);
  const browser = await chromium.launch(); let bad = 0;
  for (const f of files) {
    const page = await browser.newPage({ viewport: { width: 1200, height: 900 } });
    await page.goto('file://' + path.resolve(f));
    const problems = await page.evaluate(() => {
      const svg = document.documentElement, all = svg.getBoundingClientRect(), found = [];
      const t = [...document.querySelectorAll('text')].filter(e => e.textContent.trim())
        .map(e => { const r = e.getBoundingClientRect(); return { s: e.textContent, l: r.left, r: r.right, t: r.top + r.height * .2, b: r.bottom - r.height * .2 }; });
      t.forEach((a, i) => {
        if (a.l < all.left + 4 || a.r > all.right - 4 || a.b > all.bottom - 2) found.push(`"${a.s}" leaves the figure`);
        t.slice(i + 1).forEach(b => { if (a.l < b.r - 2 && b.l < a.r - 2 && a.t < b.b && b.t < a.b) found.push(`"${a.s}" overlaps "${b.s}"`); });
      });
      return found;
    });
    await page.locator('svg').first().screenshot({ path: path.join(out, path.basename(f, '.svg') + '.png') });
    if (problems.length) { bad++; console.log(f + '\n  ' + problems.join('\n  ')); }
    await page.close();
  }
  await browser.close(); console.log(bad ? `${bad} figures have problems` : `${files.length} figures are fine`); process.exit(bad ? 1 : 0);
})();
