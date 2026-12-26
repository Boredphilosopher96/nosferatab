const list = document.querySelector('.goods')
const money = new Intl.NumberFormat(undefined, { style: 'currency', currency: 'EUR' })
const cart = JSON.parse(localStorage.getItem('cart') ?? '[]')

function showCart() {
  const sum = cart.reduce((a, g) => a + g.price, 0)
  document.querySelector('#cart').textContent = cart.length ? `${cart.length} in your cart, ${money.format(sum)}` : 'Your cart is empty'
}

async function load(word) {
  list.setAttribute('aria-busy', 'true')
  const goods = await (await fetch(`/api/goods?q=${encodeURIComponent(word)}`)).json()
  list.replaceChildren(...goods.map((g) => {
    const li = document.createElement('li')
    li.dataset.testid = `good-${g.id}`
    li.innerHTML = '<h2></h2><p></p><button>Add</button>'
    li.querySelector('h2').textContent = g.name
    li.querySelector('p').textContent = money.format(g.price)
    li.querySelector('button').addEventListener('click', () => {
      cart.push(g)
      localStorage.setItem('cart', JSON.stringify(cart))
      setTimeout(showCart, 50)
    })
    return li
  }))
  list.removeAttribute('aria-busy')
}

let timer = 0
document.querySelector('#q').addEventListener('input', (e) => {
  clearTimeout(timer)
  timer = setTimeout(() => load(e.target.value), 80)
})
showCart()
load('')
