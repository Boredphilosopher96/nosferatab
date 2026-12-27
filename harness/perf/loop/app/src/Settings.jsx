import { useState } from 'react'
import { useOutletContext } from 'react-router'
import { Switch, Tabs } from 'radix-ui'
import { useMutation, useQueryClient } from '@tanstack/react-query'
import { api } from './api.js'

export function Settings() {
  const me = useOutletContext(), client = useQueryClient()
  const [name, setName] = useState(me.name)
  const [isDark, setDark] = useState(document.documentElement.dataset.theme === 'dark')
  const [picture, setPicture] = useState(null)
  const save = useMutation({ mutationFn: () => api('me', { name }), onSuccess: () => client.invalidateQueries({ queryKey: ['me'] }) })
  const theme = (on) => { setDark(on); document.documentElement.dataset.theme = on ? 'dark' : 'light'; localStorage.setItem('theme', on ? 'dark' : 'light') }
  return (
    <>
      <header><h1>Settings</h1></header>
      <Tabs.Root className="card" defaultValue="profile">
        <Tabs.List className="tabs" aria-label="Settings"><Tabs.Trigger value="profile">Profile</Tabs.Trigger><Tabs.Trigger value="looks">Appearance</Tabs.Trigger></Tabs.List>
        <Tabs.Content value="profile" className="fields">
          <label>Name<input value={name} onChange={(e) => setName(e.target.value)} /></label>
          <label>Picture<input type="file" accept="image/*" onChange={(e) => setPicture(URL.createObjectURL(e.target.files[0]))} /></label>
          {picture && <img src={picture} alt="Your picture" width="96" height="96" />}
          <button className="main" onClick={() => save.mutate()} disabled={save.isPending}>Save</button>
          {save.isSuccess && <p role="status" className="up">Saved</p>}
        </Tabs.Content>
        <Tabs.Content value="looks" className="fields"><label className="check"><Switch.Root className="switch" checked={isDark} onCheckedChange={theme}><Switch.Thumb className="thumb" /></Switch.Root>Dark mode</label></Tabs.Content>
      </Tabs.Root>
    </>
  )
}
