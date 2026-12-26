"use strict";

(() => {
  const Simulation = window.BuildingSimulation;
  const floorNames = Array.from({ length: 12 }, (_, floor) => Simulation.floorName(floor));
  const simulation = new Simulation();
  const byId = (id) => document.getElementById(id);
  const glyph = (count) => count === 10 ? "A" : String(count);

  function elevatorStatus(car) {
    if (car.dwellRemaining > 0) return { text: `停靠 ${car.dwellRemaining} 單位`, icon: "■", className: "dwell" };
    if (car.targetFloor >= 0 && car.targetFloor > car.floor) return { text: `前往 ${Simulation.floorName(car.targetFloor)} · 移動 ${car.segmentProgress}/2`, icon: "↑", className: "up" };
    if (car.targetFloor >= 0 && car.targetFloor < car.floor) return { text: `前往 ${Simulation.floorName(car.targetFloor)} · 移動 ${car.segmentProgress}/2`, icon: "↓", className: "down" };
    return { text: "等待派遣", icon: "—", className: "idle" };
  }

  function renderFloorPicker() {
    byId("floor-picker").innerHTML = floorNames.map((name, floor) =>
      `<button class="floor-button" type="button" data-floor="${floor}" aria-label="在 ${name} 新增乘客"><span>${name}</span><kbd>${name[0]}</kbd></button>`
    ).join("");
  }

  function renderBuilding() {
    const carByFloor = new Map();
    for (const car of simulation.elevators) {
      if (!carByFloor.has(car.floor)) carByFloor.set(car.floor, []);
      carByFloor.get(car.floor).push(car);
    }

    byId("building").innerHTML = [...floorNames].reverse().map((name) => {
      const actualFloor = floorNames.indexOf(name);
      const cars = simulation.elevators.map((car) => {
        if (car.floor !== actualFloor) return `<div class="shaft-cell"><span class="shaft-guide"></span></div>`;
        const status = elevatorStatus(car);
        return `<div class="shaft-cell"><div class="lift-car ${status.className}"><span class="car-door" aria-hidden="true"><i></i><i></i></span><span class="car-load">${glyph(car.passengers.length)}</span></div></div>`;
      }).join("");
      const waiting = simulation.waitQueues[actualFloor].length;
      const staying = simulation.stayingAtFloor(actualFloor);
      const highlighted = waiting > 0 ? "has-waiting" : "";
      const ground = actualFloor === 0;
      return `<div class="floor-row ${highlighted} ${ground ? "ground-floor" : ""}" aria-label="${name}${ground ? " 地面層 GROUND FLOOR" : ""}，候車 ${waiting} 人，樓層停留 ${staying} 人"><div class="floor-name"><span>${name}</span>${ground ? '<i class="ground-tag">GROUND</i>' : ""}</div>${cars}<div class="floor-traffic"><span class="traffic-number waiting-number">${waiting}</span><span class="traffic-label">候車</span><span class="traffic-divider">/</span><span class="traffic-number staying-number">${staying}</span><span class="traffic-label">停留</span></div></div>`;
    }).join("");
  }

  function renderElevators() {
    byId("elevator-list").innerHTML = simulation.elevators.map((car) => {
      const status = elevatorStatus(car);
      const riderList = car.passengers.map((id) => {
        const passenger = simulation.passengers.get(id);
        return passenger ? `<span class="rider-chip">#${id} <i>→</i> ${Simulation.floorName(passenger.destination)}</span>` : "";
      }).join("");
      const fill = Math.min(100, car.passengers.length * 10);
      return `<article class="elevator-card"><div class="elevator-card-top"><span class="elevator-symbol">0${car.id}</span><span class="elevator-floor">${Simulation.floorName(car.floor)}</span><span class="elevator-usage">${car.usage.toLocaleString()}<small> USE</small></span></div><div class="elevator-track"><span style="width:${fill}%"></span></div><div class="elevator-card-bottom"><span class="status-label ${status.className}"><i>${status.icon}</i>${status.text}</span><span class="load-label">${glyph(car.passengers.length)}<small> / 10</small></span></div>${riderList ? `<div class="rider-list">${riderList}</div>` : '<div class="rider-empty">車內目前無乘客</div>'}</article>`;
    }).join("");
  }

  function renderWaitingList() {
    const entries = [];
    for (let floor = 0; floor < floorNames.length; ++floor) {
      const queue = simulation.waitQueues[floor];
      queue.forEach((id, index) => {
        const passenger = simulation.passengers.get(id);
        if (passenger) entries.push({ id, floor, index, passenger });
      });
    }
    entries.sort((a, b) => a.passenger.waitingSequence - b.passenger.waitingSequence);
    byId("waiting-total").textContent = `${entries.length} WAITING`;
    byId("waiting-list").innerHTML = entries.length ? entries.slice(0, 32).map(({ id, floor, passenger }) =>
      `<article class="queue-ticket"><span class="ticket-floor">${Simulation.floorName(floor)}</span><span class="ticket-person">#${id}<small>候車 ${passenger.waitThisCall} 單位</small></span><span class="ticket-arrow">→</span><span class="ticket-destination">${Simulation.floorName(passenger.destination)}</span></article>`
    ).join("") + (entries.length > 32 ? `<p class="queue-overflow">另有 ${entries.length - 32} 位乘客候車</p>` : "") : '<p class="empty-state">目前沒有乘客候車</p>';
  }

  function renderActivity() {
    byId("activity-list").innerHTML = simulation.events.length ? simulation.events.map((event) =>
      `<li class="event-item ${event.kind}" data-event="${event.id}"><span class="event-dot"></span><span>${event.message}</span></li>`
    ).join("") : '<li class="empty-state">模擬開始後將顯示運行事件</li>';
  }

  function renderTimeTotals() {
    const total = simulation.totals.waiting + simulation.totals.riding + simulation.totals.staying;
    const rows = [
      { name: "候車", number: simulation.totals.waiting, color: "waiting-bar" },
      { name: "搭乘", number: simulation.totals.riding, color: "riding-bar" },
      { name: "樓層停留", number: simulation.totals.staying, color: "staying-bar" },
    ];
    byId("time-bars").innerHTML = rows.map(({ name, number, color }) => {
      const width = total > 0 ? number / total * 100 : 0;
      return `<div class="time-row"><div class="time-row-label"><span>${name}</span><strong>${number.toLocaleString()}<small> 單位</small></strong></div><div class="time-track"><span class="${color}" style="width:${width}%"></span></div></div>`;
    }).join("");
  }

  function render() {
    const counts = simulation.getCounts();
    const average = simulation.totals.boardings ? simulation.totals.boardedWait / simulation.totals.boardings : 0;
    const totalUsage = simulation.elevators.reduce((sum, car) => sum + car.usage, 0);
    const availableSlots = 150 - simulation.passengers.size;
    byId("time-stat").textContent = String(simulation.time).padStart(3, "0");
    byId("population-stat").innerHTML = `${simulation.passengers.size}<span class="stat-total"> / 150</span>`;
    byId("population-foot").textContent = `候車 ${counts.waiting} · 搭乘 ${counts.riding} · 樓層停留 ${counts.staying}`;
    byId("average-stat").innerHTML = `${average.toFixed(1)}<span class="stat-suffix"> 單位</span>`;
    byId("boarding-foot").textContent = `已完成 ${simulation.totals.boardings} 次搭乘呼叫 · 等候總和 ${simulation.totals.boardedWait} 單位`;
    byId("usage-stat").textContent = totalUsage.toLocaleString();
    byId("capacity-note").textContent = availableSlots > 0 ? `尚可新增 ${availableSlots} 位乘客` : "已達人數上限，自動新增已停止";
    document.querySelectorAll(".floor-button").forEach((button) => { button.disabled = availableSlots <= 0; });
    renderBuilding();
    renderElevators();
    renderWaitingList();
    renderActivity();
    renderTimeTotals();
  }

  let running = true;
  let timer = window.setInterval(() => simulation.tick(), 1000);

  function addPassengerAtFloor(floor) {
    simulation.addManualPassenger(floor);
    render();
  }

  byId("floor-picker").addEventListener("click", (event) => {
    const button = event.target.closest("button[data-floor]");
    if (button) addPassengerAtFloor(Number(button.dataset.floor));
  });

  byId("remove-button").addEventListener("click", () => {
    simulation.removeOldestPassenger();
    render();
  });

  byId("return-button").addEventListener("click", () => {
    simulation.resetElevators();
    render();
  });

  byId("pause-button").addEventListener("click", () => {
    running = !running;
    if (running) {
      timer = window.setInterval(() => simulation.tick(), 1000);
      byId("pause-button").textContent = "暫停";
      byId("running-state").textContent = "模擬運行中";
      byId("running-light").classList.remove("paused");
    } else {
      window.clearInterval(timer);
      byId("pause-button").textContent = "繼續";
      byId("running-state").textContent = "模擬已暫停";
      byId("running-light").classList.add("paused");
    }
  });

  window.addEventListener("keydown", (event) => {
    if (event.altKey || event.ctrlKey || event.metaKey) return;
    if (event.code === "Space") {
      event.preventDefault();
      byId("pause-button").click();
      return;
    }
    if (event.repeat || event.target instanceof HTMLElement && ["INPUT", "TEXTAREA", "SELECT"].includes(event.target.tagName)) return;
    const key = event.key.toUpperCase();
    if (/^[1-9]$/.test(key)) addPassengerAtFloor(Number(key) - 1);
    else if (key === "A" || key === "B" || key === "C") addPassengerAtFloor(9 + key.charCodeAt(0) - 65);
    else if (key === "-" || key === "_" || event.code === "NumpadSubtract") {
      simulation.removeOldestPassenger();
      render();
    } else if (key === "R") {
      simulation.resetElevators();
      render();
    }
  });

  simulation.onChange = render;
  renderFloorPicker();
  render();
})();
