import { useState } from 'react'
import { useNavigate } from 'react-router'
import { useQueryClient } from '@tanstack/react-query'
import { api } from './api.js'

export function Login() {
  const [problem, setProblem] = useState('')
  const [busy, setBusy] = useState(false)
  const go = useNavigate(), client = useQueryClient()
  const enter = async (e) => {
    e.preventDefault()
    const { email, password } = Object.fromEntries(new FormData(e.currentTarget))
    setBusy(true)
    setProblem('')
    try {
      await api('login', { email, password })
      await client.resetQueries()
      go('/')
    } catch (x) {
      setProblem(x.status === 401 ? 'Wrong email or password' : 'Something went wrong')
      setBusy(false)
    }
  }
  return (
    <div className="door">
      <form className="card" onSubmit={enter}>
        <div className="brand"><span className="logo">L</span>Ledgerline</div>
        <h1>Sign in</h1>
        <label>Email<input name="email" type="email" autoComplete="username" required autoFocus /></label>
        <label>Password<input name="password" type="password" autoComplete="current-password" required /></label>
        {problem && <p className="problem" role="alert">{problem}</p>}
        <button className="main" disabled={busy}>{busy ? 'Signing in…' : 'Sign in'}</button>
      </form>
    </div>
  )
}
