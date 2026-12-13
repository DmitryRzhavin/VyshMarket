'use strict';

const $ = (s, r = document) => r.querySelector(s);
const esc = s => String(s ?? '').replace(/[&<>"']/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
const sleep = ms => new Promise(r => setTimeout(r, ms));
const ROLE_RU = { buyer: 'Покупатель', seller: 'Продавец' };
const STATUS_RU = { NEW: 'Ожидает оплаты', PAID: 'Оплачен', CANCELLED: 'Отменён' };
const REASON_RU = { insufficient_funds: 'недостаточно средств', account_not_found: 'у пользователя нет счёта' };
const NOTE_RU = { insufficient_funds: 'Недостаточно средств', account_not_found: 'У вас нет счёта', cancelled_by_user: 'Вы отменили заказ' };
const EMOJI = ['🎄', '💡', '🍊', '🛋️', '☕', '🎁'];

const state = {
  token: localStorage.getItem('vm_token') || '',
  user: '', role: 'buyer', view: 'home', catalog: [], qty: {}, timer: null
};

function money(cents) {
  return (cents / 100).toLocaleString('ru-RU', { minimumFractionDigits: 2, maximumFractionDigits: 2 }) + ' ₽';
}
function priceHtml(cents) {
  const rub = Math.floor(cents / 100), kop = cents % 100;
  return `<span class="p-int">${rub.toLocaleString('ru-RU')}</span>` +
    (kop ? `<span class="p-kop">${String(kop).padStart(2, '0')}</span>` : '') +
    `<span class="p-cur">₽</span>`;
}
let toastTimer;
function toast(msg, isErr) {
  const t = $('#toast');
  t.textContent = msg;
  t.className = 'toast show' + (isErr ? ' err' : '');
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => t.className = 'toast', 3500);
}
function setLogo(el) {
  el.textContent = '🎄';
  const img = new Image();
  img.alt = '';
  img.onload = () => { el.textContent = ''; el.appendChild(img); };
  img.src = '/img/logo.png';
}

function productImg(id) {
  return `<img src="/media/products/${id}.jpg" alt="" data-id="${id}" data-step="0" onerror="imgFallback(this)">`;
}
function imgFallback(img) {
  const id = img.dataset.id, step = +img.dataset.step;
  const next = [`/media/products/${id}.png`, `/img/products/${id}.jpg`];
  if (step < next.length) { img.dataset.step = step + 1; img.src = next[step]; }
  else img.remove();
}

async function api(method, path, body, opts = {}) {
  const headers = { 'Content-Type': 'application/json', ...(opts.headers || {}) };
  if (state.token) headers['Authorization'] = 'Bearer ' + state.token;
  const r = await fetch(path, { method, headers, body: body ? JSON.stringify(body) : undefined });
  let data = null;
  try { data = await r.json(); } catch (e) { }
  if (r.status === 401 && !opts.noRedirect) {
    signOutLocal();
    throw new Error('Сессия истекла, войдите снова');
  }
  if (!r.ok) {
    const err = new Error((data && data.message) || ('Ошибка ' + r.status));
    err.code = data && data.error;
    throw err;
  }
  return data;
}

/* ---------- экран входа ---------- */
const auth = { mode: 'login', role: 'buyer' };

function authError(msg) {
  const e = $('#auth-error');
  e.hidden = !msg;
  e.textContent = msg || '';
}
function updateLoginEnabled() {
  $('#btn-login').disabled = !($('#f-username').value.trim() && $('#f-password').value);
}
function setAuthMode(mode) {
  auth.mode = mode;
  const reg = mode === 'register';
  $('#auth-title').textContent = reg ? 'Регистрация' : 'Войти';
  $('#row-password').hidden = reg;
  $('#btn-login').hidden = reg;
  $('#back-link').hidden = !reg;
  $('#gen-box').hidden = true;
  $('#btn-register').className = reg ? 'btn primary' : 'btn secondary';
  authError('');
  updateLoginEnabled();
}
function showGenerated(password, note) {
  $('#gen-note').textContent = note;
  $('#gen-pass').value = password;
  $('#gen-box').hidden = false;
  $('#f-password').value = password;
  $('#btn-login').hidden = false;
  updateLoginEnabled();
}

document.querySelectorAll('.role').forEach(b => b.onclick = () => {
  auth.role = b.dataset.role;
  document.querySelectorAll('.role').forEach(x => x.classList.toggle('active', x === b));
  authError('');
});
$('#f-username').addEventListener('input', () => { authError(''); updateLoginEnabled(); });
$('#f-password').addEventListener('input', updateLoginEnabled);
$('#back-link').onclick = e => { e.preventDefault(); setAuthMode('login'); };

const EYE = '<svg viewBox="0 0 24 24" width="20" height="20" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><path d="M2 12s3.6-7 10-7 10 7 10 7-3.6 7-10 7S2 12 2 12z"/><circle cx="12" cy="12" r="3"/></svg>';
const EYE_OFF = '<svg viewBox="0 0 24 24" width="20" height="20" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round"><path d="M2 12s3.6-7 10-7 10 7 10 7-3.6 7-10 7S2 12 2 12z"/><circle cx="12" cy="12" r="3"/><path d="M3 3l18 18"/></svg>';
$('#pw-toggle').onclick = () => {
  const input = $('#f-password');
  const show = input.type === 'password';
  input.type = show ? 'text' : 'password';
  $('#pw-toggle').innerHTML = show ? EYE_OFF : EYE;
  const label = show ? 'Скрыть пароль' : 'Показать пароль';
  $('#pw-toggle').title = label;
  $('#pw-toggle').setAttribute('aria-label', label);
};

$('#btn-register').onclick = async () => {
  if (auth.mode === 'login') { setAuthMode('register'); return; }
  const username = $('#f-username').value.trim();
  if (!username) return authError('Введите имя пользователя');
  try {
    const r = await api('POST', '/auth/register', { username, role: auth.role }, { noRedirect: true });
    authError('');
    showGenerated(r.password, 'Аккаунт создан. Ваш пароль — запомните его');
  } catch (e) { authError(e.message); }
};

$('#forgot').onclick = async e => {
  e.preventDefault();
  const username = $('#f-username').value.trim();
  if (!username) return authError('Введите имя пользователя');
  try {
    const r = await api('POST', '/auth/forgot', { username, role: auth.role }, { noRedirect: true });
    authError('');
    showGenerated(r.password, 'Ваш пароль обновлён, запомните его');
  } catch (e) { authError(e.message); }
};

$('#auth-card').onsubmit = async e => {
  e.preventDefault();
  if (auth.mode === 'register' && $('#btn-login').hidden) return $('#btn-register').click();
  const username = $('#f-username').value.trim();
  const password = $('#f-password').value;
  if (!username || !password) return;
  try {
    const r = await api('POST', '/auth/login', { username, password, role: auth.role }, { noRedirect: true });
    state.token = r.token; state.user = r.username; state.role = r.role;
    localStorage.setItem('vm_token', r.token);
    enterApp();
  } catch (err) { authError(err.message); }
};

/* ---------- вход / выход ---------- */
function showAuth() {
  clearInterval(state.timer);
  $('#app').hidden = true;
  $('#auth-screen').hidden = false;
  $('#f-username').value = ''; $('#f-password').value = '';
  $('#f-password').type = 'password'; $('#pw-toggle').innerHTML = EYE;
  setAuthMode('login');
}
function signOutLocal() {
  state.token = ''; state.user = ''; state.catalog = []; state.qty = {};
  localStorage.removeItem('vm_token');
  showAuth();
}
$('#btn-logout').onclick = async () => {
  try { await api('POST', '/auth/logout', null, { noRedirect: true }); } catch (e) { }
  signOutLocal();
};

function enterApp() {
  $('#auth-screen').hidden = true;
  $('#app').hidden = false;
  $('#menu-name').textContent = state.user;
  state.balance = undefined;
  $('#menu-role').textContent = ROLE_RU[state.role];
  const buyer = state.role === 'buyer';
  $('#menu-account').hidden = !buyer;
  $('#balance-bar').hidden = !buyer;
  $('#nav').innerHTML = buyer
    ? '<button data-view="home">Главная</button><button data-view="orders">Мои заказы</button>'
    : '<button data-view="home">Главная</button><button data-view="sales">Мои продажи</button>';
  $('#nav').querySelectorAll('button').forEach(b => b.onclick = () => go(b.dataset.view));
  go('home');
  clearInterval(state.timer);
  state.timer = setInterval(tick, 2500);
}

async function boot() {
  setLogo($('#logo-auth')); setLogo($('#logo-top'));
  if (state.token) {
    try {
      const me = await api('GET', '/auth/verify', null, { noRedirect: true });
      state.user = me.username; state.role = me.role;
      return enterApp();
    } catch (e) { state.token = ''; localStorage.removeItem('vm_token'); }
  }
  showAuth();
}

$('#home-link').onclick = () => { if (!$('#app').hidden) go('home'); };


/* ---------- профиль ---------- */
$('#profile-btn').onclick = e => { e.stopPropagation(); $('#profile-menu').hidden = !$('#profile-menu').hidden; };
document.addEventListener('click', e => { if (!e.target.closest('.tb-right')) $('#profile-menu').hidden = true; });

function accHint(msg) {
  const h = $('#acc-hint');
  h.textContent = msg;
  h.hidden = false;
  clearTimeout(accHint.t);
  accHint.t = setTimeout(() => { h.hidden = true; }, 3500);
}

$('#btn-create-acc').onclick = async () => {
  if (typeof state.balance === 'number') return accHint('Счёт уже открыт — повторно создать нельзя');
  try { await api('POST', '/accounts'); toast('Счёт создан'); } catch (e) { toast(e.message, true); }
  refreshBalance();
};

$('#btn-topup').onclick = async () => {
  if (typeof state.balance !== 'number') return accHint('Сначала создайте счёт');
  const rub = parseFloat($('#topup-rub').value);
  if (!(rub > 0)) return accHint('Введите положительную сумму');
  try {
    await api('POST', '/accounts/topup', { amount_cents: Math.round(rub * 100) });
    toast('Счёт пополнен на ' + rub.toLocaleString('ru-RU') + ' ₽');
    $('#topup-rub').value = '';
  } catch (e) { toast(e.message, true); }
  refreshBalance();
};

function updateAccountControls() {
  const has = typeof state.balance === 'number';
  $('#btn-topup').disabled = !has;
  $('#topup-rub').disabled = !has;
  $('#btn-topup').title = has ? '' : 'Сначала создайте счёт';
}

function updateBuyButtons() {
  document.querySelectorAll('#view .card').forEach(card => {
    const p = state.catalog.find(x => x.id === +card.dataset.id);
    if (!p) return;
    const total = p.price_cents * (state.qty[p.id] || 1);
    const has = typeof state.balance === 'number';
    const ok = has && state.balance >= total;
    card.querySelector('.buy').disabled = !ok;
    card.querySelector('.buy-hint').textContent =
      ok || state.balance === undefined ? '' : (has ? 'Недостаточно средств' : 'Нет счёта');
  });
}

async function refreshBalance() {
  if (state.role !== 'buyer') return;
  const bar = $('#balance-text'), menu = $('#menu-balance');
  try {
    const b = await api('GET', '/accounts/balance');
    state.balance = b.balance_cents;
    bar.className = ''; bar.textContent = 'Остаток на счёте: ' + money(b.balance_cents);
    menu.className = 'bal-value'; menu.textContent = money(b.balance_cents);
  } catch (e) {
    if (e.code === 'account_not_found') {
      state.balance = null;
      bar.className = 'none'; bar.textContent = 'Нет счёта';
      menu.className = 'bal-value none'; menu.textContent = 'Нет счёта';
    }
  }
  updateAccountControls();
  updateBuyButtons();
}

/* ---------- навигация ---------- */
function go(view) {
  state.view = view;
  $('#view').dataset.rendered = '';
  $('#nav').querySelectorAll('button').forEach(b => b.classList.toggle('active', b.dataset.view === view));
  render();
}
async function tick() {
  refreshBalance();
  if (state.view === 'orders' || state.role === 'seller') render();
}
async function render() {
  try {
    if (state.role === 'seller')
      return await (state.view === 'sales' ? renderSales() : renderSellerHome());
    if (state.view === 'orders') return await renderOrders();
    await renderCatalog();
  } catch (e) { toast(e.message, true); }
  refreshBalance();
}

/* ---------- каталог покупателя ---------- */
function cardHtml(p) {
  const q = state.qty[p.id] || 1;
  return `<article class="card" data-id="${p.id}">
    <div class="card-img"><span class="ph">${EMOJI[(p.id - 1) % EMOJI.length]}</span>
      ${productImg(p.id)}</div>
    <div class="card-mid">
      <h3>${esc(p.name)}</h3>
      ${p.description ? `<p class="desc">${esc(p.description)}</p>` : ''}
      <span class="seller-chip">Продавец: ${esc(p.seller_id)}</span>
    </div>
    <div class="card-buy">
      <div class="qty">
        <button class="minus ${q > 1 ? '' : 'off'}" data-act="dec" aria-label="Меньше">−</button>
        <input class="q" type="number" min="1" max="100" step="1" value="${q}" inputmode="numeric" aria-label="Количество">
        <button data-act="inc" aria-label="Больше">+</button>
      </div>
      <div class="price">${priceHtml(p.price_cents * q)}<span class="unit">${q > 1 ? money(p.price_cents) + ' × ' + q : ''}</span></div>
      <button class="buy" data-act="buy" disabled>Купить</button>
      <div class="buy-hint"></div>
    </div>
  </article>`;
}
function updateCard(card) {
  const p = state.catalog.find(x => x.id === +card.dataset.id);
  const q = state.qty[p.id] || 1;
  const qin = card.querySelector('.q');
  if (qin.value !== String(q)) qin.value = q;
  card.querySelector('.minus').classList.toggle('off', q <= 1);
  card.querySelector('.price').innerHTML =
    priceHtml(p.price_cents * q) + `<span class="unit">${q > 1 ? money(p.price_cents) + ' × ' + q : ''}</span>`;
  updateBuyButtons();
}
async function renderCatalog() {
  const root = $('#view');
  if (root.dataset.rendered === 'catalog') return;
  state.catalog = (await api('GET', '/catalog')).products;
  root.dataset.rendered = 'catalog';
  root.innerHTML = '<div class="list">' + state.catalog.map(cardHtml).join('') + '</div>';
  updateBuyButtons();
}

$('#view').addEventListener('click', async e => {
  const btn = e.target.closest('[data-act]');
  if (!btn) return;
  const act = btn.dataset.act;
  if (act === 'cancel-order') return cancelOrder(btn.dataset.id, btn);
  if (act === 'add-product') return openAdd();
  if (act === 'delete-product') return deleteProduct(+btn.dataset.id, btn.dataset.name);
  const card = btn.closest('.card');
  if (!card) return;
  const id = +card.dataset.id;
  const q = state.qty[id] || 1;
  if (act === 'inc') { state.qty[id] = Math.min(100, q + 1); updateCard(card); }
  if (act === 'dec') { state.qty[id] = Math.max(1, q - 1); updateCard(card); }
  if (act === 'buy') { normalizeQty(card); openPay(id); }
});

async function cancelOrder(orderId, btn) {
  btn.disabled = true;
  try {
    await api('POST', '/orders/' + orderId + '/cancel');
    toast('Вы отменили заказ');
    refreshBalance();
    renderOrders();
  } catch (e) {
    toast(e.message, true);
    btn.disabled = false;
  }
}

function normalizeQty(card) {
  const input = card.querySelector('.q');
  let v = parseInt(input.value, 10);
  if (!Number.isFinite(v) || v < 1) { v = 1; toast('Минимальное количество — 1', true); }
  else if (v > 100) { v = 100; toast('Максимальное количество — 100', true); }
  state.qty[+card.dataset.id] = v;
  updateCard(card);
}
$('#view').addEventListener('input', e => {
  const input = e.target.closest('.q');
  if (!input) return;
  const v = parseInt(input.value, 10);
  if (Number.isFinite(v) && v >= 1 && v <= 100) {
    const card = input.closest('.card');
    state.qty[+card.dataset.id] = v;
    updateCard(card);
  }
});
$('#view').addEventListener('change', e => {
  const input = e.target.closest('.q');
  if (input) normalizeQty(input.closest('.card'));
});
$('#view').addEventListener('keydown', e => {
  if (e.target.classList.contains('q') && e.key === 'Enter') e.target.blur();
});


/* ---------- окно оплаты ---------- */
function uuid() {
  if (window.crypto && crypto.randomUUID) return crypto.randomUUID();
  return 'xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx'.replace(/[xy]/g, c => {
    const r = Math.random() * 16 | 0;
    return (c === 'x' ? r : (r & 3 | 8)).toString(16);
  });
}
function payStatus(text, kind) {
  const st = $('#pay-status');
  st.hidden = false;
  st.className = 'pay-status ' + (kind || '');
  st.textContent = text;
}
function openPay(id) {
  const p = state.catalog.find(x => x.id === id);
  const q = state.qty[id] || 1;
  const total = p.price_cents * q;
  if (!(typeof state.balance === 'number' && state.balance >= total))
    return toast('Недостаточно средств или нет счёта', true);
  clearInterval(state.payTimer);
  state.pay = { p, q, total, key: uuid(), orderId: null, deadline: 0, final: false, busy: false };
  $('#pay-name').textContent = p.name;
  $('#pay-desc').textContent = p.description || '';
  $('#pay-desc').hidden = !p.description;
  $('#pay-seller').textContent = 'Продавец: ' + p.seller_id;
  $('#pay-qty').textContent = q + ' шт.';
  $('#pay-total').textContent = money(total);
  $('#pay-img').innerHTML = '<span class="ph">' + EMOJI[(p.id - 1) % EMOJI.length] +
    '</span>' + productImg(p.id);
  $('#pay-status').hidden = true;
  $('#pay-confirm').textContent = 'Оплатить';
  $('#pay-confirm').disabled = false;
  $('#pay-cancel').hidden = true;
  $('#pay-cancel').disabled = false;
  $('#pay-modal').hidden = false;
}
function closePay() {
  clearInterval(state.payTimer);
  $('#pay-modal').hidden = true;
  state.pay = null;
}
function payTick() {
  const s = state.pay;
  if (!s || s.final) return;
  const left = Math.max(0, Math.ceil((s.deadline - Date.now()) / 1000));
  if (left > 0) {
    payStatus('Обрабатывается… до отправки на оплату ' + left + ' с. Заказ можно отменить', 'warn');
  } else {
    payStatus('Оплата проводится…', 'warn');
    $('#pay-cancel').hidden = true;
  }
}
function startCountdown(sec) {
  state.pay.deadline = Date.now() + sec * 1000;
  $('#pay-cancel').hidden = false;
  clearInterval(state.payTimer);
  state.payTimer = setInterval(payTick, 250);
  payTick();
}
function finishPay(o) {
  const s = state.pay;
  if (!s) return;
  s.final = true;
  clearInterval(state.payTimer);
  $('#pay-cancel').hidden = true;
  if (o.status === 'PAID') payStatus('Заказ оплачен ✅', 'ok');
  else if (o.reason === 'cancelled_by_user') payStatus('Вы отменили заказ', 'bad');
  else payStatus('Заказ отменён: ' + (NOTE_RU[o.reason] || o.reason || '').toLowerCase(), 'bad');
  $('#pay-confirm').textContent = 'Закрыть';
  $('#pay-confirm').disabled = false;
}
function updatePayModal(o) {
  const s = state.pay;
  if (!s || s.final) return;
  if (o.status === 'NEW') s.deadline = Date.now() + o.seconds_left * 1000;
  else finishPay(o);
}

$('#pay-confirm').onclick = async () => {
  const s = state.pay;
  if (!s) return;
  if (s.final) return closePay();
  if (s.busy || s.orderId) return;
  s.busy = true;
  $('#pay-confirm').disabled = true;
  payStatus('Отправляем заказ…', 'warn');
  try {
    const o = await api('POST', '/orders', { product_id: s.p.id, quantity: s.q },
      { headers: { 'Idempotency-Key': s.key } });
    s.orderId = o.id;
    if (o.status !== 'NEW') finishPay(o); else startCountdown(o.seconds_left);
    trackOrder(o.id);
  } catch (e) {
    s.busy = false;
    $('#pay-confirm').disabled = false;
    payStatus(e.message, 'bad');
  }
};
$('#pay-cancel').onclick = async () => {
  const s = state.pay;
  if (!s || !s.orderId || s.final) return;
  $('#pay-cancel').disabled = true;
  try {
    await api('POST', '/orders/' + s.orderId + '/cancel');
    finishPay({ status: 'CANCELLED', reason: 'cancelled_by_user' });
    refreshBalance();
  } catch (e) {
    $('#pay-cancel').disabled = false;
    toast(e.message, true);
  }
};
$('#pay-close').onclick = closePay;
document.addEventListener('keydown', e => {
  if (e.key === 'Escape' && !$('#pay-modal').hidden) closePay();
});

async function trackOrder(id) {
  for (let i = 0; i < 90; i++) {
    await sleep(1000);
    let o;
    try { o = await api('GET', '/orders/' + id); } catch (e) { return; }
    const inModal = state.pay && state.pay.orderId === id && !$('#pay-modal').hidden;
    if (inModal) updatePayModal(o);
    if (o.status !== 'NEW') {
      if (!inModal) {
        toast(o.status === 'PAID' ? 'Заказ оплачен ✅'
          : 'Заказ отменён: ' + (NOTE_RU[o.reason] || o.reason || '').toLowerCase(), o.status !== 'PAID');
      }
      refreshBalance();
      return;
    }
  }
}

/* ---------- заказы ---------- */
function orderStatusHtml(o, now) {
  if (o.status === 'NEW' && o.seconds_left > 0)
    return `<span class="badge NEW">В обработке</span>
      <span class="cd" data-end="${now + o.seconds_left * 1000}"></span>
      <button class="btn small secondary row-cancel" data-act="cancel-order" data-id="${o.id}">Отменить</button>`;
  if (o.status === 'NEW') return '<span class="badge NEW">Оплачивается</span>';
  if (o.status === 'PAID') return '<span class="badge PAID">Оплачен</span>';
  return '<span class="badge CANCELLED">Отменён</span>' +
    (o.reason ? `<div class="muted small">${esc(NOTE_RU[o.reason] || o.reason)}</div>` : '');
}

function tickCountdowns() {
  document.querySelectorAll('.cd').forEach(el => {
    const left = Math.max(0, Math.ceil((+el.dataset.end - Date.now()) / 1000));
    if (left > 0) {
      el.textContent = 'до отправки на оплату: ' + left + ' с';
    } else {
      el.textContent = 'отправляется на оплату…';
      const b = el.closest('td').querySelector('[data-act="cancel-order"]');
      if (b) b.hidden = true;
    }
  });
}
setInterval(tickCountdowns, 1000);

async function renderOrders() {
  const { orders } = await api('GET', '/orders');
  const root = $('#view');
  const sig = JSON.stringify(orders.map(o => [o.id, o.status, o.reason || '', o.seconds_left > 0]));
  if (root.dataset.rendered === 'orders' && sig === state.ordersSig) return;
  state.ordersSig = sig;
  root.dataset.rendered = 'orders';
  if (!orders.length) {
    root.innerHTML = '<div class="panel"><h2>Мои заказы</h2><p class="muted">Заказов пока нет.</p></div>';
    return;
  }
  const now = Date.now();
  root.innerHTML = '<div class="panel"><h2>Мои заказы</h2><table>' +
    '<tr><th>Создан</th><th>Товар</th><th>Кол-во</th><th>Сумма</th><th>Статус</th></tr>' +
    orders.map(o => `<tr>
      <td>${esc(o.created_at.replace('T', ' ').replace('Z', ''))}</td>
      <td>${esc(o.product_name)}</td><td>${o.quantity}</td><td>${money(o.amount_cents)}</td>
      <td>${orderStatusHtml(o, now)}</td></tr>`).join('') +
    '</table></div>';
  tickCountdowns();
}

/* ---------- продавец (временная главная) ---------- */
/* ---------- продавец: главная ---------- */
function sellerCardHtml(p) {
  return `<article class="card" data-id="${p.id}">
    <div class="card-img"><span class="ph">${EMOJI[(p.id - 1) % EMOJI.length]}</span>
      ${productImg(p.id)}</div>
    <div class="card-mid">
      <h3>${esc(p.name)}</h3>
      ${p.description ? `<p class="desc">${esc(p.description)}</p>` : ''}
    </div>
    <div class="card-buy">
      <div class="price">${priceHtml(p.price_cents)}</div>
      <button class="btn small secondary danger" data-act="delete-product" data-id="${p.id}" data-name="${esc(p.name)}">Удалить</button>
    </div>
  </article>`;
}

async function renderSellerHome() {
  const root = $('#view');
  if (root.dataset.rendered === 'seller-home') return;
  root.dataset.rendered = 'seller-home';
  try {
    const all = (await api('GET', '/catalog')).products;
    const mine = all.filter(p => p.seller_id === state.user);
    root.innerHTML = `<div class="add-box"><button class="btn primary" data-act="add-product">Добавить товар</button></div>
      <div class="list">` + (mine.length ? mine.map(sellerCardHtml).join('')
        : '<div class="panel muted">У вас пока нет опубликованных товаров.</div>') + '</div>';
  } catch (e) {
    root.dataset.rendered = '';
    throw e;
  }
}

async function deleteProduct(id, name) {
  if (!confirm('Удалить товар «' + name + '»? Он исчезнет из каталога, история продаж сохранится.')) return;
  try {
    await api('DELETE', '/seller/product/' + id);
    toast('Товар удалён');
    $('#view').dataset.rendered = '';
    renderSellerHome();
  } catch (e) { toast(e.message, true); }
}

/* ---------- продавец: окно «Добавить товар» ---------- */
const MAX_IMG = 20 * 1024 * 1024;
const addState = { file: null, url: null };

function addError(msg) {
  const e = $('#add-error');
  e.hidden = !msg;
  e.textContent = msg || '';
}
function setPreview(file) {
  if (addState.url) URL.revokeObjectURL(addState.url);
  addState.url = null;
  if (file) {
    addState.url = URL.createObjectURL(file);
    $('#add-preview img').src = addState.url;
    $('#add-preview').hidden = false;
    $('#add-file-name').textContent = file.name;
  } else {
    $('#add-preview').hidden = true;
    $('#add-file-name').textContent = 'Файл не выбран';
  }
}
function openAdd() {
  $('#add-form').reset();
  addState.file = null;
  setPreview(null);
  addError('');
  $('#add-count').textContent = '0';
  $('#add-submit').disabled = false;
  $('#add-modal').hidden = false;
}
function closeAdd() { $('#add-modal').hidden = true; }

$('#add-pick').onclick = () => $('#add-file').click();
$('#add-file').onchange = () => {
  const f = $('#add-file').files[0];
  addError('');
  if (!f) return;
  const typeOk = !f.type || f.type === 'image/png' || f.type === 'image/jpeg';
  if (!/\.(png|jpe?g)$/i.test(f.name) || !typeOk || f.size > MAX_IMG) {
    $('#add-file').value = '';
    addState.file = null;
    setPreview(null);
    addError('Не удалось загрузить это фото, выберите другое');
    return;
  }
  addState.file = f;
  setPreview(f);
};
$('#add-desc').oninput = () => { $('#add-count').textContent = $('#add-desc').value.length; };
$('#add-close').onclick = closeAdd;
document.addEventListener('keydown', e => {
  if (e.key === 'Escape' && !$('#add-modal').hidden) closeAdd();
});

$('#add-form').onsubmit = async e => {
  e.preventDefault();
  const name = $('#add-name').value.trim();
  const desc = $('#add-desc').value.trim();
  const rub = parseFloat($('#add-price').value);
  if (!name) return addError('Введите название товара');
  if (!(rub > 0)) return addError('Введите цену больше нуля');
  const qs = 'name=' + encodeURIComponent(name) + '&description=' + encodeURIComponent(desc) +
    '&price_cents=' + Math.round(rub * 100);
  const headers = { 'Authorization': 'Bearer ' + state.token };
  if (addState.file) headers['Content-Type'] = addState.file.type || 'image/jpeg';
  $('#add-submit').disabled = true;
  try {
    const r = await fetch('/seller/product?' + qs, { method: 'POST', headers, body: addState.file || undefined });
    let data = null;
    try { data = await r.json(); } catch (err) { }
    if (r.status === 401) { signOutLocal(); return; }
    if (!r.ok) throw new Error((data && data.message) || ('Ошибка ' + r.status));
    closeAdd();
    toast('Товар опубликован');
    $('#view').dataset.rendered = '';
    renderSellerHome();
  } catch (err) {
    addError(err.message);
    $('#add-submit').disabled = false;
  }
};

/* ---------- продавец: мои продажи ---------- */
function saleStatusHtml(s) {
  const note = {
    cancelled_by_user: 'Отменён покупателем', insufficient_funds: 'Недостаточно средств у покупателя',
    account_not_found: 'У покупателя нет счёта'
  };
  if (s.status === 'PAID') return '<span class="badge PAID">Оплачен</span>';
  if (s.status === 'NEW') return '<span class="badge NEW">В обработке</span>';
  return '<span class="badge CANCELLED">Отменён</span>' +
    (s.reason ? `<div class="muted small">${esc(note[s.reason] || s.reason)}</div>` : '');
}
function saleCardHtml(s) {
  return `<article class="sale">
    <div class="sale-img"><span class="ph">🎁</span>${productImg(s.product_id)}</div>
    <div class="sale-info"><b>${esc(s.product_name)}</b>
      <span class="muted small">${s.quantity} шт. · покупатель ${esc(s.user_id)}</span>
      <span class="muted small">${esc(s.created_at.replace('T', ' ').replace('Z', ''))}</span></div>
    <div class="sale-right"><div class="sale-sum">${money(s.amount_cents)}</div>${saleStatusHtml(s)}</div>
  </article>`;
}
async function renderSales() {
  const root = $('#view');
  const d = await api('GET', '/seller/sales');
  const sig = JSON.stringify([d.totals, d.sales.map(s => [s.id, s.status])]);
  if (root.dataset.rendered === 'sales' && sig === state.salesSig) return;
  state.salesSig = sig;
  root.dataset.rendered = 'sales';
  const t = d.totals;
  const avg = t.orders_paid ? Math.round(t.revenue_cents / t.orders_paid) : null;
  const tiles = [
    ['Сумма продаж', money(t.revenue_cents)],
    ['Товаров куплено', t.items_sold + ' шт.'],
    ['Товаров отменено', t.items_cancelled + ' шт.'],
    ['Средний чек', avg === null ? '—' : money(avg)]
  ];
  root.innerHTML = '<div class="tiles">' +
    tiles.map(x => `<div class="tile"><span class="t-label">${x[0]}</span><span class="t-value">${x[1]}</span></div>`).join('') +
    '</div><div class="list">' +
    (d.sales.length ? d.sales.map(saleCardHtml).join('') : '<div class="panel muted">Продаж пока нет.</div>') +
    '</div>';
}

boot();
