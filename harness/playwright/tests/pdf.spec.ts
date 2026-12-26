// Files made with page.pdf().
import { expect, test } from '@playwright/test'

/** Sizes of the sheets in points. Objects of a PDF file are plain text, only what is drawn is compressed. */
function sheets(file: Buffer): number[][] {
  return [...file.toString('latin1').matchAll(/\/MediaBox\s*\[0 0 ([\d.]+) ([\d.]+)\]/g)].map((m) => [Math.round(+m[1]), Math.round(+m[2])])
}

test('a page is printed on sheets and stays as it was', async ({ page }) => {
  await page.goto('/shop.html')
  await page.evaluate(() => {
    document.body.insertAdjacentHTML('beforeend', '<div id=tall style="height:3000px">tall</div>')
    const seen: string[] = []
    Object.assign(window, { seen })
    addEventListener('beforeprint', () => seen.push('before'))
    addEventListener('afterprint', () => seen.push('after'))
    scrollTo(0, 500)
  })
  const before = await page.screenshot()
  const file = await page.pdf({ format: 'A4', printBackground: true, displayHeaderFooter: true, margin: { top: '1in' } })
  expect(file.subarray(0, 5).toString()).toBe('%PDF-')
  const all = sheets(file)
  expect(all.length).toBeGreaterThan(2)
  expect(all[0]).toEqual([596, 843])
  expect(await page.evaluate(() => [scrollY, matchMedia('print').matches, ...(window as unknown as { seen: string[] }).seen])).toEqual([500, false, 'before', 'after'])
  expect((await page.screenshot()).equals(before)).toBe(true)

  expect(sheets(await page.pdf({ landscape: true, pageRanges: '1' }))).toEqual([[792, 612]])
  await page.addStyleTag({ content: '@page { size: 300px 400px }' })
  expect(sheets(await page.pdf({ preferCSSPageSize: true, pageRanges: '2-3' }))).toEqual([[225, 300], [225, 300]])
  await expect(page.pdf({ pageRanges: '900' })).rejects.toThrow('Page range exceeds page count')
})
