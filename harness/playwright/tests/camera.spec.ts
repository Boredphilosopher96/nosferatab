// A page with a camera and a microphone, as Chromium's switches for tests make them up. No real device is ever used.
import { chromium, expect, test } from '@playwright/test'

const CALL = `<!doctype html><video id=me autoplay muted playsinline></video><button>Camera</button><p></p><script>
let stream
document.querySelector('button').onclick = async () => {
  if (stream) { for (const t of stream.getVideoTracks()) t.enabled = !t.enabled; return }
  try {
    stream = await navigator.mediaDevices.getUserMedia({ audio: true, video: { width: 1280, height: 720 } })
    me.srcObject = stream
    document.querySelector('p').textContent = stream.getTracks().map((t) => t.kind + ': ' + t.label).join(', ')
  } catch (e) { document.querySelector('p').textContent = e.name }
}
</script>`

const call = async (args: string[], use: (page: import('@playwright/test').Page) => Promise<void>) => {
  const browser = await chromium.launch({ executablePath: process.env.BROWSER, args })
  try {
    const page = await browser.newPage()
    await page.route('**/call.html', (r) => r.fulfill({ contentType: 'text/html', body: CALL }))
    await page.goto('http://localhost/call.html')
    await use(page)
  } finally { await browser.close() }
}
const pixel = (page: import('@playwright/test').Page) => page.evaluate(() => {
  const video = document.querySelector('video')!, canvas = Object.assign(document.createElement('canvas'), { width: 1280, height: 720 }), pen = canvas.getContext('2d')!
  pen.drawImage(video, 0, 0)
  return [...pen.getImageData(300, 600, 1, 1).data]
})

test('a call with the camera made up for tests', async () => {
  await call(['--use-fake-device-for-media-stream', '--use-fake-ui-for-media-stream'], async (page) => {
    await page.getByRole('button', { name: 'Camera' }).click()
    await expect(page.getByText('audio: Fake Default Audio Input, video: fake_device_0')).toBeVisible()
    const video = page.locator('video')
    await expect.poll(() => video.evaluate((v: HTMLVideoElement) => [v.readyState, v.paused, v.videoWidth, v.videoHeight, v.duration === Infinity])).toEqual([4, false, 1280, 720, true])
    await expect(video).toHaveCSS('width', '1280px')
    // Green while it is on, and black while it is off.
    await expect.poll(() => pixel(page)).toEqual([0, expect.any(Number), 0, 255])
    expect((await pixel(page))[1]).toBeGreaterThan(100)
    await page.getByRole('button', { name: 'Camera' }).click()
    await expect.poll(() => pixel(page)).toEqual([0, 0, 0, 255])
    const kinds = await page.evaluate(async () => (await navigator.mediaDevices.enumerateDevices()).map((d) => d.kind))
    expect(kinds).toEqual(['audioinput', 'audioinput', 'audioinput', 'videoinput', 'audiooutput', 'audiooutput', 'audiooutput'])
    const why = await page.evaluate(() => navigator.mediaDevices.getUserMedia({ video: { width: { exact: 9999 } } }).catch((e) => [e.name, e.constraint]))
    expect(why).toEqual(['OverconstrainedError', 'width'])
  })
})

test('no camera is there without the switches', async () => {
  await call([], async (page) => {
    await page.getByRole('button', { name: 'Camera' }).click()
    await expect(page.getByText('NotFoundError')).toBeVisible()
    expect(await page.evaluate(() => navigator.mediaDevices.enumerateDevices())).toEqual([])
  })
})

test('a stream of a canvas plays in a video', async ({ page }) => {
  await page.setContent('<canvas width=100 height=60></canvas><video muted playsinline></video>')
  const seen = await page.evaluate(async () => {
    const canvas = document.querySelector('canvas')!, video = document.querySelector('video')!, pen = canvas.getContext('2d')!
    pen.fillStyle = 'red'
    pen.fillRect(0, 0, 100, 60)
    video.srcObject = canvas.captureStream()
    await video.play()
    const copy = document.createElement('canvas').getContext('2d')!
    copy.drawImage(video, 0, 0)
    return [video.videoWidth, video.videoHeight, copy.getImageData(5, 5, 1, 1).data[0] > 200]
  })
  expect(seen).toEqual([100, 60, true])
})
