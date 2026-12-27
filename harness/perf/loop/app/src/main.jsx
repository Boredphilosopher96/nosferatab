import { StrictMode } from 'react'
import { createRoot } from 'react-dom/client'
import { BrowserRouter } from 'react-router'
import { QueryClient, QueryClientProvider } from '@tanstack/react-query'
import { App } from './App.jsx'
import './style.css'

document.documentElement.dataset.release = import.meta.env.VITE_RELEASE ?? 'a'
document.documentElement.dataset.theme = localStorage.getItem('theme') ?? 'light'
const client = new QueryClient({ defaultOptions: { queries: { retry: false, staleTime: 5_000 } } })
createRoot(document.getElementById('root')).render(
  <StrictMode>
    <QueryClientProvider client={client}><BrowserRouter><App /></BrowserRouter></QueryClientProvider>
  </StrictMode>,
)
