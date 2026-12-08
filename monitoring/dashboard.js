"use strict";

const $ = id => document.getElementById(id);
const jobs = ["사냥꾼", null, "해커", "상인", "탐구자", "경비"];
const actions = ["휴식", "사냥", "추격", "거래", "해킹", "탐구", "회복", "이사 중"];
const monsterNames = ["정찰형", "장갑형", "보스"];
const colors = {npc: "#087f77", monster: "#cd345a", player: "#b47b12", text: "#60738b"};
const pages = {overview: "전체 현황", npcs: "NPC 상태", towns: "마을 현황", monsters: "몬스터 현황"};
let snapshot = null, selectedId = null, session = null, lastSequence = null;
let activePage = "overview", dataMode = "live", townOptionsSignature = "";
let pollTimer = null, activeRequest = null, requestEpoch = 0, mapPicks = [];
const history = [], expandedTowns = new Set();
const number = value => Number.isFinite(Number(value)) ? Number(value) : 0;
const fmt = value => number(value).toLocaleString("ko-KR", {maximumFractionDigits: 1});
const healthRatio = item => Math.max(0, Math.min(1, number(item.health) / Math.max(1, number(item.maxHealth))));
const pointText = point => point ? `${fmt(point.x)}, ${fmt(point.y)}` : "—";
const townName = id => snapshot?.towns.find(town => town.id === id)?.name ?? "미지정";
const inCombat = npc => npc.defendingRaid || npc.actionId === 2 || npc.againstPlayer || number(npc.targetNpc) > 0 || number(npc.attackCooldown) > 0;

function node(tag, className = "", text = "") {
  const result = document.createElement(tag);
  result.className = className;
  result.textContent = String(text);
  return result;
}
function option(select, value, label) {
  const item = node("option", "", label);
  item.value = String(value); select.append(item);
}
jobs.forEach((job, index) => { if (job) option($("job-filter"), index, job); });
if (location.protocol === "http:" || location.protocol === "https:") {
  $("server-link").href = location.origin + "/";
  $("connection-help").querySelector("a").href = location.origin + "/";
  $("connection-help").querySelector("a").textContent = location.origin + " 열기";
}

function showPage(page) {
  if (!Object.hasOwn(pages, page)) return;
  activePage = page;
  for (const key of Object.keys(pages)) $("page-" + key).hidden = key !== page;
  document.querySelectorAll(".nav-item").forEach(button => {
    const active = button.dataset.page === page;
    button.classList.toggle("active", active);
    if (active) button.setAttribute("aria-current", "page"); else button.removeAttribute("aria-current");
  });
  $("page-title").textContent = pages[page];
  renderActivePage();
}
function viewNpcs(town = "", status = "") {
  $("town-filter").value = String(town);
  $("health-filter").value = status;
  $("search").value = ""; $("job-filter").value = "";
  showPage("npcs");
}
function metric(label, value, caption, alert = false) {
  const card = node("article", `metric${alert ? " alert" : ""}`);
  card.append(node("div", "label", label), node("div", "value", value), node("small", "", caption));
  return card;
}
function healthCell(item) {
  const cell = node("td", "", `${fmt(item.health)} / ${fmt(item.maxHealth)}`);
  const bar = node("div", `health${healthRatio(item) < .3 ? " low" : ""}`);
  const fill = node("span"); fill.style.width = `${healthRatio(item) * 100}%`;
  bar.append(fill); cell.append(bar); return cell;
}
function renderSummary() {
  const c = snapshot.counts;
  const attention = snapshot.npcs.filter(npc => !npc.alive || healthRatio(npc) < .3).length;
  $("metrics").replaceChildren(
    metric("전체 NPC", `${fmt(c.npcs)}명`, `기준 ${fmt(c.expectedNpcs)} · 생존 ${fmt(c.aliveNpcs)}명`, c.npcs !== c.expectedNpcs),
    metric("전체 몬스터", `${fmt(c.monsters)}마리`, `상한 ${fmt(c.monsterLimit)} · 일반 ${fmt(c.regularMonsters)} · 보스 ${fmt(c.bosses)}`, c.monsters > c.monsterLimit),
    metric("주의가 필요한 NPC", `${fmt(attention)}명`, `체력 30% 미만 또는 사망 · 교전 ${fmt(snapshot.npcs.filter(inCombat).length)}명`, attention > 0),
    metric("마을", `${fmt(snapshot.towns.length)}곳`, `몹 보충 간격 ${fmt(c.respawnIntervalSeconds)}초`)
  );
  $("nav-npcs").textContent = fmt(c.npcs);
  $("nav-towns").textContent = fmt(snapshot.towns.length);
  $("nav-monsters").textContent = fmt(c.monsters);
  $("sequence").textContent = `#${fmt(snapshot.sequence)} · ${snapshot.paused ? "일시정지" : "게임 진행"}`;
  const signature = JSON.stringify(snapshot.towns.map(town => [town.id, town.name]));
  if (signature !== townOptionsSignature) {
    const current = $("town-filter").value;
    $("town-filter").replaceChildren(); option($("town-filter"), "", "전체 마을");
    snapshot.towns.forEach(town => option($("town-filter"), town.id, town.name));
    $("town-filter").value = snapshot.towns.some(town => String(town.id) === current) ? current : "";
    townOptionsSignature = signature;
  }
  $("download").disabled = false;
}
function renderOverview() {
  $("town-summary").replaceChildren(...snapshot.towns.map(town => {
    const row = node("tr"), name = node("td"), button = node("button", "npc-link", town.name);
    button.dataset.monitorFocus = `town-overview-${town.id}`;
    button.addEventListener("click", () => viewNpcs(town.id)); name.append(button);
    const ratio = number(town.residentMaxHealth) > 0 ? number(town.residentHealth) / number(town.residentMaxHealth) : 0;
    row.append(name, node("td", "", `${fmt(town.residents)}명`), node("td", "", `${fmt(town.aliveResidents)}명`),
      node("td", "", `${fmt(town.presentNpcs)}명`), node("td", "", `${fmt(100 * ratio)}%`));
    return row;
  }));
  $("town-empty").hidden = snapshot.towns.length > 0;
  const alerts = [], c = snapshot.counts;
  function alert(title, text, callback) {
    const item = node("div", "alert-row"); item.append(node("strong", "", title), node("span", "", text));
    if (callback) { const button = node("button", "text-button", "관련 NPC 보기"); button.addEventListener("click", callback); item.append(button); }
    alerts.push(item);
  }
  if (c.npcs !== c.expectedNpcs) alert("NPC 인원이 기준과 다릅니다", `현재 ${fmt(c.npcs)}명 / 기준 ${fmt(c.expectedNpcs)}명`, () => viewNpcs());
  if (c.monsters > c.monsterLimit) alert("몬스터 수가 상한을 초과했습니다", `현재 ${fmt(c.monsters)}마리 / 상한 ${fmt(c.monsterLimit)}마리`);
  const dead = snapshot.npcs.filter(npc => !npc.alive).length;
  const low = snapshot.npcs.filter(npc => npc.alive && healthRatio(npc) < .3).length;
  if (dead) alert("사망 / 부활 대기", `주민 ${fmt(dead)}명`, () => viewNpcs("", "dead"));
  if (low) alert("체력이 낮은 주민", `생존 주민 ${fmt(low)}명의 체력이 30% 미만입니다.`, () => viewNpcs("", "low"));
  if (snapshot.events?.raidTown >= 0) {
    alert("마을 몬스터 습격", `${townName(snapshot.events.raidTown)} · 남은 시간 ${fmt(snapshot.events.raidRemaining)}초`,
      () => viewNpcs(snapshot.events.raidTown));
  }
  if (!alerts.length) { const ok = node("div", "alert-row ok"); ok.append(node("strong", "", "개체 수와 주민 체력 정상"), node("span", "", "현재 수신 상태에서 기준 이탈이나 체력 부족이 없습니다.")); alerts.push(ok); }
  $("alerts").replaceChildren(...alerts);
  $("activity").replaceChildren(...[
    `거래 ${fmt(snapshot.society.trades)}회`, `NPC 사냥 ${fmt(snapshot.society.hunts)}회`,
    `약탈 ${fmt(snapshot.society.raids)}회`, `편지 도착 ${fmt(snapshot.society.lettersDelivered)}건`,
    `이사 ${fmt(snapshot.society.migrations)}회`, `전리품 ${fmt(c.loot)}개`, `활성 청크 ${fmt(c.loadedChunks)}개`
  ].map(text => node("span", "", text)));
  $("news").replaceChildren(...(snapshot.news.length ? snapshot.news.slice(-8) : ["수신된 이벤트가 없습니다."]).map(text => node("li", "", text)));
  drawMap(); drawHistory();
}
function renderTowns() {
  $("towns").replaceChildren(...snapshot.towns.map(town => {
    const card = node("article", "town"), header = node("div", "town-header"), button = node("button", "text-button", "주민 보기");
    button.dataset.monitorFocus = `town-list-${town.id}`;
    button.addEventListener("click", () => viewNpcs(town.id)); header.append(node("h3", "", town.name), button);
    const grid = node("div", "grid");
    const percent = number(town.residentMaxHealth) > 0 ? 100 * number(town.residentHealth) / number(town.residentMaxHealth) : 0;
    for (const [label, value] of [
      ["소속 / 생존 NPC", `${fmt(town.residents)} / ${fmt(town.aliveResidents)}명`], ["현재 마을 내 NPC", `${fmt(town.presentNpcs)}명`],
      ["시장 자금 / 재고", `${fmt(town.treasury)} / ${fmt(town.stock)}`], ["주민 총자산", `${fmt(town.residentCredits)} 크레딧`],
      ["주민 체력 합계 비율", `${fmt(percent)}%`], ["빈집 / 전체 주택", `${fmt(town.vacantHouses)} / ${fmt(town.housingCapacity)}`],
      ["주민 부품 / 깨달음", `${fmt(town.residentCargo)} / ${fmt(town.residentInsight)}`],
      ["경제 / 안전 / 탐구", `${fmt(town.prosperity)} / ${fmt(town.safety)} / ${fmt(town.learning)}`]
    ]) { const cell = node("div"); cell.append(node("span", "label", label), node("strong", "", value)); grid.append(cell); }
    const details = node("details"); details.open = expandedTowns.has(town.id);
    details.append(node("summary", "", "직업·행동 분포 자세히 보기"), node("div", "summary",
      jobs.flatMap((job, i) => job ? [`${job} ${fmt(town.jobs?.[i])}명`] : []).join(" · ") + "\n" +
      actions.map((action, i) => `${action} ${fmt(town.actions?.[i])}명`).join(" · ")));
    details.firstElementChild.dataset.monitorFocus = `town-details-${town.id}`;
    details.addEventListener("toggle", () => { if (details.isConnected) { if (details.open) expandedTowns.add(town.id); else expandedTowns.delete(town.id); } });
    card.append(header, grid, details); return card;
  }));
}
function renderNpcs() {
  if (!snapshot) return;
  const focused = document.activeElement?.dataset.npcId;
  const search = $("search").value.trim().toLocaleLowerCase();
  const town = $("town-filter").value, job = $("job-filter").value, status = $("health-filter").value;
  const rows = snapshot.npcs.filter(npc => {
    if (search && !`${npc.id} ${npc.name}`.toLocaleLowerCase().includes(search)) return false;
    if (town !== "" && String(npc.home) !== town) return false;
    if (job !== "" && String(npc.jobId) !== job) return false;
    if (status === "low" && (healthRatio(npc) >= .3 || !npc.alive)) return false;
    if (status === "combat" && !inCombat(npc)) return false;
    if (status === "outside" && npc.inSafeZone) return false;
    if (status === "dead" && npc.alive) return false;
    return true;
  });
  const sort = $("sort").value;
  rows.sort((a,b) => (sort === "health" ? healthRatio(a) - healthRatio(b) : sort === "credits" ? number(b.credits) - number(a.credits)
    : sort === "insight" ? number(b.insight) - number(a.insight) : 0) || number(a.id) - number(b.id));
  const body = $("npc-rows");
  const existing = new Map([...body.children].map(row => [row.dataset.npcId, row]));
  const live = new Set();
  rows.forEach((npc, index) => {
    const key = String(npc.id); live.add(key);
    let row = existing.get(key);
    if (!row) {
      row = node("tr"); row.dataset.npcId = key;
      const name = node("td"), button = node("button", "npc-link");
      button.dataset.npcId = key;
      button.addEventListener("click", () => { selectedId = npc.id; renderNpcs(); });
      name.append(button);
      const profession = node("td"), action = node("td");
      profession.append(node("span"), node("span", "sub"));
      action.append(node("span"), node("span", "sub"));
      const health = node("td"), bar = node("div", "health");
      bar.append(node("span")); health.append(node("span"), bar);
      const assets = node("td"); assets.append(node("span"), node("span", "sub"));
      row.append(name, profession, action, health, assets);
    }
    row.classList.toggle("selected", npc.id === selectedId);
    const cells = row.children, button = cells[0].firstElementChild;
    button.textContent = `${npc.name} #${npc.id}`;
    button.setAttribute("aria-pressed", String(npc.id === selectedId));
    cells[1].children[0].textContent = townName(npc.home); cells[1].children[1].textContent = npc.job;
    cells[2].children[0].textContent = npc.defendingRaid ? "마을 방어" : npc.action;
    cells[2].children[1].textContent = `${npc.inSafeZone ? "마을 안" : "마을 밖"}${inCombat(npc) ? " · 교전" : ""}`;
    cells[3].children[0].textContent = `${fmt(npc.health)} / ${fmt(npc.maxHealth)}`;
    cells[3].children[1].classList.toggle("low", healthRatio(npc) < .3);
    cells[3].children[1].firstElementChild.style.width = `${healthRatio(npc) * 100}%`;
    cells[4].children[0].textContent = `${fmt(npc.credits)} 크레딧`;
    cells[4].children[1].textContent = `부품 ${fmt(npc.cargo)} · 깨달음 ${fmt(npc.insight)}`;
    if (body.children[index] !== row) body.insertBefore(row, body.children[index] ?? null);
  });
  for (const row of [...body.children]) if (!live.has(row.dataset.npcId)) row.remove();
  if (focused) [...$("npc-rows").querySelectorAll("button")].find(button => button.dataset.npcId === focused)?.focus({preventScroll:true});
  $("visible-count").textContent = `${fmt(rows.length)} / ${fmt(snapshot.npcs.length)}명 표시 · 이름을 선택하면 상세 정보 표시`;
  $("empty").hidden = rows.length !== 0; $("empty").textContent = snapshot.npcs.length ? "조건에 맞는 NPC가 없습니다. 필터를 변경해 주세요." : "수신된 NPC가 없습니다.";
  renderDetail();
}
function renderMonsters() {
  const filter = $("monster-filter").value;
  const rows = snapshot.monsters.filter(item => filter === "" || String(item.kind) === filter);
  $("monster-count").textContent = `${fmt(rows.length)} / ${fmt(snapshot.monsters.length)}마리 표시`;
  const c = snapshot.counts;
  $("spawn-info").textContent = `전체 ${fmt(c.monsters)} / 상한 ${fmt(c.monsterLimit)}마리 · 일반 ${fmt(c.regularMonsters)} · 보스 ${fmt(c.bosses)} · 보충 간격 ${fmt(c.respawnIntervalSeconds)}초`;
  $("monster-rows").replaceChildren(...rows.map(item => {
    const row = node("tr"), a = item.position, b = snapshot.player.position;
    row.append(node("td", "", item.id), node("td", "", (monsterNames[item.kind] ?? "미분류") + (item.fieldBoss ? " / 야전" : item.raidTown >= 0 ? " / 습격" : "")), healthCell(item),
      node("td", "", fmt(Math.hypot(number(a.x) - number(b.x), number(a.y) - number(b.y)))), node("td", "", pointText(a))); return row;
  }));
  $("monster-empty").hidden = rows.length > 0;
  $("monster-empty").textContent = snapshot.monsters.length ? "선택한 종류의 몬스터가 없습니다." : "현재 수신된 몬스터가 없습니다.";
}
function renderActivePage() {
  if (!snapshot) return;
  const focused = document.activeElement?.dataset.monitorFocus;
  if (activePage === "overview") renderOverview();
  if (activePage === "npcs") renderNpcs();
  if (activePage === "towns") renderTowns();
  if (activePage === "monsters") renderMonsters();
  if (focused) [...document.querySelectorAll("[data-monitor-focus]")].find(item => item.dataset.monitorFocus === focused)?.focus({preventScroll:true});
}

function renderDetail() {
  const npc = snapshot.npcs.find(item => item.id === selectedId);
  if (!npc) {
    $("detail").replaceChildren(node("h3", "", "NPC 상세"), node("p", "muted", "목록에서 주민을 선택하세요."));
    return;
  }
  const list = node("dl");
  const target = npc.againstPlayer ? "플레이어" : npc.targetNpc ? `NPC #${npc.targetNpc}` : "없음";
  for (const [label, value] of [
    ["소속 / 직업", `${townName(npc.home)} / ${npc.job}`], ["행동", npc.action],
    ["내 집", `${townName(npc.home)} ${number(npc.houseSlot) + 1}번 집`],
    ["집 입구", pointText(npc.housePosition)],
    ["알고 있는 소문", `${npc.reports?.length ?? 0}개 마을`],
    ["이사 재검토", `${fmt(npc.migrationCooldown)}초 후`],
    ["생존", npc.alive ? "생존" : "사망"], ["체력", `${fmt(npc.health)} / ${fmt(npc.maxHealth)}`],
    ["자산 / 부품", `${fmt(npc.credits)} / ${fmt(npc.cargo)}`], ["깨달음", fmt(npc.insight)],
    ["악명", fmt(npc.notoriety)], ["공격 대상", target], ["현재 위치", pointText(npc.position)],
    ["목표 위치", pointText(npc.destination)], ["목표 마을", townName(npc.destinationTown)],
    ["작업 / 쿨타임", `${fmt(npc.workSeconds)}초 / ${fmt(npc.attackCooldown)}초`],
    ["목표 결정 횟수", npc.decisions], ["부활 대기", `${fmt(npc.recoverySeconds)}초`]
  ]) list.append(node("dt", "", label), node("dd", "", value));
  const weights = node("div", "weights");
  for (const [label, key] of [["생존", "survival"], ["재산", "wealth"], ["탐구", "insight"], ["약탈", "plunder"]]) {
    const value = number(npc.weights?.[key]);
    const bar = node("div", "weight-bar"), fill = node("span");
    fill.style.width = `${Math.max(0, Math.min(1, value / (key === "plunder" ? 1 : 3))) * 100}%`;
    bar.append(fill);
    weights.append(node("span", "", `${label} ${fmt(value)}`), bar);
  }
  $("detail").replaceChildren(node("h3", "", `${npc.name} #${npc.id}`), list, node("h3", "", "행동 성향"), weights);
  if (npc.reports?.length) {
    const rumors = node("ul", "news");
    for (const report of npc.reports) {
      const age = Math.max(0, number(snapshot.society.simulationTime) - number(report.timestamp));
      rumors.append(node("li", "", `${townName(report.town)} · 경제 ${fmt(report.prosperity)} / 안전 ${fmt(report.safety)} / 탐구 ${fmt(report.learning)} · ${fmt(age)}초 전 정보`));
    }
    $("detail").append(node("h3", "", "전달받은 마을 소문"), rumors);
  }
}

function canvasContext(id) {
  const canvas = $(id), rect = canvas.getBoundingClientRect(), ratio = window.devicePixelRatio || 1;
  canvas.width = Math.max(1, Math.round(rect.width * ratio));
  canvas.height = Math.max(1, Math.round(rect.height * ratio));
  const ctx = canvas.getContext("2d");
  ctx.scale(ratio, ratio);
  return {ctx, width: rect.width, height: rect.height};
}

function drawMap() {
  if (!snapshot || $("page-overview").hidden) return;
  const {ctx, width, height} = canvasContext("map");
  const points = [...snapshot.towns, ...snapshot.npcs, ...snapshot.monsters, ...(snapshot.houses ?? []), snapshot.player].map(item => item.position);
  const xs = points.map(p => number(p.x)), ys = points.map(p => number(p.y));
  const margin = Math.max(250, ...snapshot.towns.map(town => number(town.safeRadius))) + 40;
  let minX = Math.min(0, ...xs) - margin, maxX = Math.max(1920, ...xs) + margin;
  let minY = Math.min(0, ...ys) - margin, maxY = Math.max(1920, ...ys) + margin;
  const mode = $("map-focus").value;
  const selectedNpc = snapshot.npcs.find(item => item.id === selectedId);
  const center = mode === "selected" ? selectedNpc?.position : snapshot.player.position;
  if (mode !== "world" && center) {
    minX = number(center.x) - 1200; maxX = number(center.x) + 1200;
    minY = number(center.y) - 1200; maxY = number(center.y) + 1200;
  }
  const scale = Math.min((width - 40) / (maxX - minX), (height - 40) / (maxY - minY));
  const originX = (width - (maxX - minX) * scale) / 2, originY = (height - (maxY - minY) * scale) / 2;
  const project = p => [originX + (number(p.x) - minX) * scale, originY + (number(p.y) - minY) * scale];
  ctx.strokeStyle = "#e0e8f2"; ctx.lineWidth = 1;
  for (let i = 0; i <= 6; i++) {
    const x = 20 + (width - 40) * i / 6, y = 20 + (height - 40) * i / 6;
    ctx.beginPath(); ctx.moveTo(x, 20); ctx.lineTo(x, height - 20); ctx.stroke();
    ctx.beginPath(); ctx.moveTo(20, y); ctx.lineTo(width - 20, y); ctx.stroke();
  }
  for (const town of snapshot.towns) {
    const [x, y] = project(town.position);
    ctx.beginPath(); ctx.arc(x, y, Math.max(2, number(town.safeRadius) * scale), 0, Math.PI * 2);
    ctx.fillStyle = "#e1f2ee"; ctx.fill(); ctx.strokeStyle = colors.npc; ctx.stroke();
    ctx.fillStyle = colors.text; ctx.font = "13px sans-serif"; ctx.fillText(town.name, x + 8, y - 10);
  }
  for (const house of snapshot.houses ?? []) {
    const [x, y] = project(house.position);
    ctx.fillStyle = house.owner === selectedId ? colors.player : house.owner ? "#879bb3" : "#c5d0dc";
    ctx.fillRect(x - 1.5, y - 1.5, 3, 3);
  }
  function dot(item, color, size) {
    const [x, y] = project(item.position);
    ctx.beginPath(); ctx.arc(x, y, size, 0, Math.PI * 2); ctx.fillStyle = color; ctx.fill();
  }
  mapPicks = snapshot.npcs.map(item => ({id: item.id, point: project(item.position)}));
  snapshot.npcs.forEach(item => dot(item, colors.npc, 3));
  snapshot.monsters.forEach(item => dot(item, colors.monster, item.kind === 2 ? 6 : 4));
  dot(snapshot.player, colors.player, 5);
  const selected = snapshot.npcs.find(item => item.id === selectedId);
  if (selected) {
    const [x, y] = project(selected.position);
    ctx.strokeStyle = "#80baff"; ctx.lineWidth = 2; ctx.strokeRect(x - 7, y - 7, 14, 14);
  }
}

function drawHistory() {
  if ($("page-overview").hidden) return;
  const {ctx, width, height} = canvasContext("history");
  if (!history.length) return;
  const top = Math.max(10, ...history.flatMap(item => [item.npcs, item.monsters]));
  ctx.font = "13px sans-serif"; ctx.fillStyle = colors.text; ctx.strokeStyle = "#e0e8f2";
  for (let i = 0; i <= 4; i++) {
    const y = 22 + (height - 48) * i / 4;
    ctx.fillText(fmt(top * (1 - i / 4)), 5, y + 3);
    ctx.beginPath(); ctx.moveTo(36, y); ctx.lineTo(width - 12, y); ctx.stroke();
  }
  for (const [key, color] of [["npcs", colors.npc], ["monsters", colors.monster]]) {
    ctx.beginPath(); ctx.lineWidth = 2; ctx.strokeStyle = color;
    history.forEach((item, i) => {
      const x = 36 + (width - 48) * i / Math.max(1, history.length - 1);
      const y = 22 + (height - 48) * (1 - item[key] / top);
      if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
    });
    ctx.stroke();
  }
}

function validateSnapshot(data) {
  if (!data || data.schemaVersion !== 1 || !Array.isArray(data.npcs) || !Array.isArray(data.towns)
      || !Array.isArray(data.monsters) || !Array.isArray(data.news) || !data.counts || !data.player || !data.society
      || typeof data.session !== "string" || !Number.isFinite(data.timestampMs)) throw new Error("지원하지 않는 월드 JSON 형식입니다.");
  if (data.houses !== undefined && !Array.isArray(data.houses)) throw new Error("주택 정보는 배열이어야 합니다.");
  for (const list of [data.npcs, data.towns, data.monsters, data.houses ?? [], [data.player]]) {
    if (list.some(item => !item || !item.position || !Number.isFinite(item.position.x) || !Number.isFinite(item.position.y))) throw new Error("개체의 위치 정보가 올바르지 않습니다.");
  }
  if (data.counts.npcs !== data.npcs.length || data.counts.monsters !== data.monsters.length) throw new Error("JSON의 개체 수와 목록 길이가 다릅니다.");
  return data;
}
function acceptSnapshot(data) {
  snapshot = validateSnapshot(data);
  if (session !== data.session) { history.length = 0; lastSequence = null; selectedId = null; expandedTowns.clear(); session = data.session; }
  if (lastSequence !== data.sequence) {
    history.push({npcs:number(data.counts.npcs), monsters:number(data.counts.monsters)});
    if (history.length > 120) history.shift();
    lastSequence = data.sequence;
  }
  renderSummary(); renderActivePage(); updateFreshness();
}
function updateFreshness() {
  if (!snapshot) return;
  const age = Math.max(0, (Date.now() - snapshot.timestampMs) / 1000);
  const file = dataMode === "file", stale = age > 3;
  $("status").className = `badge${file || stale || snapshot.paused ? " stale" : ""}`;
  $("status").textContent = file ? "JSON 파일 조회" : stale ? "데이터 갱신 중단" : snapshot.paused ? "게임 일시정지" : "실시간 수신 중";
  $("updated").textContent = `${new Date(snapshot.timestampMs).toLocaleTimeString("ko-KR")} 기준${file ? "" : ` · ${fmt(age)}초 전`}`;
  $("message").textContent = file ? "저장된 JSON 파일의 상태입니다. 실시간 수신으로 돌아가려면 ‘다시 연결’을 선택하세요."
    : stale ? "마지막으로 수신한 상태를 표시 중입니다. 게임 실행과 JSON 전달 상태를 확인하세요."
    : snapshot.paused ? "게임이 일시정지되어 있습니다. JSON 수신은 계속됩니다." : snapshot.society.objective || "월드 상태를 실시간으로 수신하고 있습니다.";
}
function stopPolling() {
  requestEpoch++; clearTimeout(pollTimer); activeRequest?.abort(); activeRequest = null;
}
async function poll(epoch) {
  if (dataMode !== "live" || epoch !== requestEpoch) return;
  const controller = new AbortController(); activeRequest = controller;
  const timeout = setTimeout(() => controller.abort(), 2500);
  try {
    const response = await fetch("/api/state", {cache:"no-store", signal:controller.signal});
    const data = await response.json();
    if (!response.ok) throw new Error(data.error || "JSON 수신 실패");
    if (epoch !== requestEpoch) return;
    acceptSnapshot(data); $("connection-help").hidden = true;
  } catch (error) {
    if (epoch !== requestEpoch) return;
    $("status").className = "badge error"; $("status").textContent = snapshot ? "수신 중단" : "연결 대기";
    $("message").textContent = `${snapshot ? "마지막 상태를 유지합니다. " : ""}${error.name === "AbortError" ? "서버 응답 시간이 초과되었습니다." : error instanceof TypeError ? "로컬 서버에 연결할 수 없습니다. 실행 방법을 확인해 주세요." : error.message}`;
    $("connection-help").hidden = !!snapshot;
    if (snapshot) $("updated").textContent = `마지막 수신 ${new Date(snapshot.timestampMs).toLocaleTimeString("ko-KR")}`;
  } finally {
    clearTimeout(timeout);
    if (epoch === requestEpoch && dataMode === "live") { activeRequest = null; pollTimer = setTimeout(() => poll(epoch), 500); }
  }
}
function startLive() {
  stopPolling(); dataMode = "live";
  $("source-label").textContent = "로컬 서버"; $("footer-source").textContent = "GET /api/state · 0.5초 간격";
  if (location.protocol === "file:") {
    $("connection-help").hidden = false;
    $("status").className = "badge waiting"; $("status").textContent = "파일로 열림";
    $("message").textContent = "화면은 파일로도 열 수 있습니다. 실시간 JSON 수신은 로컬 서버 주소에서 이용하세요.";
    return;
  }
  poll(requestEpoch);
}
for (const id of ["search", "town-filter", "job-filter", "health-filter", "sort"]) $(id).addEventListener(id === "search" ? "input" : "change", renderNpcs);
$("monster-filter").addEventListener("change", () => { if (snapshot) renderMonsters(); });
$("map-focus").addEventListener("change", drawMap);
$("clear-filters").addEventListener("click", () => { $("sort").value = "id"; viewNpcs(); });
document.addEventListener("click", event => { const button = event.target.closest("[data-page]"); if (button) showPage(button.dataset.page); });
$("resume-live").addEventListener("click", () => { if (location.protocol === "file:") location.href = $("server-link").href; else startLive(); });
$("import-json").addEventListener("click", () => $("json-file").click());
$("json-file").addEventListener("change", async event => {
  const file = event.target.files?.[0]; if (!file) return;
  try {
    if (file.size > 2 * 1024 * 1024) throw new Error("JSON 파일은 2MB 이하여야 합니다.");
    const data = validateSnapshot(JSON.parse(await file.text()));
    stopPolling(); dataMode = "file";
    $("source-label").textContent = "JSON 파일"; $("footer-source").textContent = file.name;
    $("connection-help").hidden = true; acceptSnapshot(data);
  } catch (error) { $("message").textContent = `JSON 파일을 열 수 없습니다. ${error.message}`; }
  finally { event.target.value = ""; }
});
$("download").addEventListener("click", () => {
  if (!snapshot) return;
  const url = URL.createObjectURL(new Blob([JSON.stringify(snapshot,null,2)], {type:"application/json"}));
  const link = node("a"); link.href = url; link.download = `nox-state-${snapshot.timestampMs}.json`;
  document.body.append(link); link.click(); link.remove(); setTimeout(() => URL.revokeObjectURL(url), 1000);
});
$("map").addEventListener("click", event => {
  if (!snapshot || !mapPicks.length) return;
  const rect = $("map").getBoundingClientRect();
  const picks = mapPicks.map(item => ({...item, distance:Math.hypot(item.point[0] - (event.clientX - rect.left), item.point[1] - (event.clientY - rect.top))})).sort((a,b) => a.distance - b.distance);
  if (picks[0].distance < 12) { selectedId = picks[0].id; viewNpcs(); }
});
window.addEventListener("resize", () => { drawMap(); drawHistory(); });
startLive();
