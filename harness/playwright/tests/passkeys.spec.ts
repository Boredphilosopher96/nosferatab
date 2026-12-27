import http from 'node:http'
import { createHash, createPublicKey, verify } from 'node:crypto'
import type { AddressInfo } from 'node:net'
import type { CDPSession } from '@playwright/test'
import { test, expect } from '@playwright/test'

// Passkeys belong to a name, which the other tests' server doesn't have.
const PAGE = `<!doctype html><button id=up>Create a passkey</button><button id=in>Sign in</button><output></output>
<script type=module>
  const out = document.querySelector('output'), challenge = new TextEncoder().encode('made up'), text = b => new Uint8Array(b).toBase64()
  const show = f => async () => { try { out.textContent = JSON.stringify(await f()) } catch (e) { out.textContent = e.name } }
  const algorithm = Number(new URL(location).searchParams.get('alg') ?? -7)
  up.onclick = show(async () => {
    const made = await navigator.credentials.create({ publicKey: {
      challenge, rp: { name: 'Shop' }, user: { id: new TextEncoder().encode('ada'), name: 'ada', displayName: 'Ada' },
      pubKeyCredParams: [{ type: 'public-key', alg: algorithm }], authenticatorSelection: { residentKey: 'required', userVerification: 'required' },
    } })
    return { id: made.id, key: text(made.response.getPublicKey()) }
  })
  document.querySelector('#in').onclick = show(async () => {
    const { id, response: r } = await navigator.credentials.get({ publicKey: { challenge } })
    return { id, user: new TextDecoder().decode(r.userHandle), data: text(r.authenticatorData), client: text(r.clientDataJSON), signature: text(r.signature) }
  })
</script>`
let server: http.Server, home: string

test.beforeAll(async () => {
  server = http.createServer((_, res) => res.setHeader('content-type', 'text/html').end(PAGE)).listen(0)
  await new Promise(done => server.once('listening', done))
  home = `http://localhost:${(server.address() as AddressInfo).port}/`
})
test.afterAll(() => { server.close() })

const addDevice = async (cdp: CDPSession, more = {}) => {
  await cdp.send('WebAuthn.enable')
  const options = { protocol: 'ctap2', transport: 'internal', hasResidentKey: true, hasUserVerification: true, isUserVerified: true, ...more } as const
  return (await cdp.send('WebAuthn.addVirtualAuthenticator', { options })).authenticatorId
}

for (const [name, alg, hash] of [['ES256', -7, 'sha256'], ['ES384', -35, 'sha384'], ['Ed25519', -8, null], ['RS256', -257, 'sha256']] as const) {
  test(`a passkey signs somebody in with ${name}`, async ({ page, context }) => {
    const cdp = await context.newCDPSession(page), device = await addDevice(cdp), heard: string[] = []
    cdp.on('WebAuthn.credentialAdded', e => heard.push(`added ${e.credential.userName}`))
    cdp.on('WebAuthn.credentialAsserted', e => heard.push(`used ${e.credential.signCount}`))
    await page.goto(`${home}?alg=${alg}`)
    await page.getByText('Create a passkey').click()
    await expect(page.locator('output')).toContainText('key')
    const made = JSON.parse(await page.locator('output').innerText())

    // The keys stay when the page is loaded again.
    await page.reload()
    await page.getByText('Sign in').click()
    await expect(page.locator('output')).toContainText('signature')
    const used = JSON.parse(await page.locator('output').innerText()), bytes = (text: string) => Buffer.from(text, 'base64')
    expect(used).toMatchObject({ id: made.id, user: 'ada' })
    expect(JSON.parse(bytes(used.client).toString())).toMatchObject({ type: 'webauthn.get', origin: new URL(home).origin, crossOrigin: false })
    const signed = Buffer.concat([bytes(used.data), createHash('sha256').update(bytes(used.client)).digest()])
    expect(verify(hash, signed, createPublicKey({ key: bytes(made.key), format: 'der', type: 'spki' }), bytes(used.signature))).toBe(true)
    await expect.poll(() => heard).toEqual(['added ada', 'used 2'])
    const { credentials } = await cdp.send('WebAuthn.getCredentials', { authenticatorId: device })
    expect(credentials).toHaveLength(1)
  })
}

test('a passkey that nobody confirms', async ({ page, context }) => {
  const cdp = await context.newCDPSession(page), device = await addDevice(cdp)
  await cdp.send('WebAuthn.setUserVerified', { authenticatorId: device, isUserVerified: false })
  await page.goto(home)
  await page.getByText('Create a passkey').click()
  await expect(page.locator('output')).toHaveText('NotAllowedError')
})
