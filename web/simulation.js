/* The browser simulation follows the rules documented in ../README.md. */
(function (global) {
  "use strict";

  const FLOOR_COUNT = 12;
  const ELEVATOR_COUNT = 3;
  const CAPACITY = 10;
  const POPULATION_LIMIT = 150;
  const FLOOR_NAMES = ["1F", "2F", "3F", "4F", "5F", "6F", "7F", "8F", "9F", "AF", "BF", "CF"];

  class BuildingSimulation {
    constructor() {
      this.passengers = new Map();
      this.waitQueues = Array.from({ length: FLOOR_COUNT }, () => []);
      this.elevators = Array.from({ length: ELEVATOR_COUNT }, (_, index) => ({
        id: index + 1,
        floor: 0,
        targetFloor: -1,
        segmentProgress: 0,
        dwellRemaining: 0,
        usage: 0,
        passengers: [],
      }));
      this.time = 0;
      this.nextPassengerId = 1;
      this.waitingSequence = 0;
      this.totals = { waiting: 0, riding: 0, staying: 0, boardedWait: 0, boardings: 0 };
      this.events = [];
      this.onChange = null;
    }

    static floorName(floor) {
      return FLOOR_NAMES[floor] || "?";
    }

    onEvent(message, kind = "normal") {
      this.events.unshift({ message, kind, id: `${Date.now()}-${Math.random()}` });
      this.events.length = Math.min(this.events.length, 7);
    }

    notify() {
      if (this.onChange) this.onChange(this);
    }

    enqueue(passenger) {
      passenger.phase = "waiting";
      passenger.elevator = -1;
      passenger.waitThisCall = 0;
      passenger.waitingSequence = ++this.waitingSequence;
      this.waitQueues[passenger.currentFloor].push(passenger.id);
    }

    addPassenger(origin, destination = null, source = "手動乘客") {
      if (!Number.isInteger(origin) || origin < 0 || origin >= FLOOR_COUNT) return false;
      if (this.passengers.size >= POPULATION_LIMIT) {
        this.onEvent("系統已達 150 人上限，無法新增乘客。", "warning");
        return false;
      }
      if (destination === null) {
        const draw = Math.floor(Math.random() * (FLOOR_COUNT - 1));
        destination = draw >= origin ? draw + 1 : draw;
      }
      const passenger = {
        id: this.nextPassengerId++,
        currentFloor: origin,
        destination,
        elevator: -1,
        stayRemaining: 0,
        returningHome: false,
        phase: "waiting",
        waitingSequence: 0,
        waitThisCall: 0,
        lifetimeWaiting: 0,
        lifetimeRiding: 0,
        lifetimeStaying: 0,
      };
      this.passengers.set(passenger.id, passenger);
      this.enqueue(passenger);
      this.onEvent(`${source} #${passenger.id}：${BuildingSimulation.floorName(origin)} → ${BuildingSimulation.floorName(destination)}`, source === "自動乘客" ? "auto" : "normal");
      return true;
    }

    addManualPassenger(floor) {
      return this.addPassenger(floor);
    }

    removeOldestPassenger() {
      if (this.passengers.size === 0) {
        this.onEvent("目前沒有乘客可以移除。", "warning");
        return false;
      }
      const [id, passenger] = this.passengers.entries().next().value;
      if (passenger.phase === "waiting") {
        const queue = this.waitQueues[passenger.currentFloor];
        this.waitQueues[passenger.currentFloor] = queue.filter((queuedId) => queuedId !== id);
      } else if (passenger.phase === "riding" && passenger.elevator >= 0) {
        const car = this.elevators[passenger.elevator];
        car.passengers = car.passengers.filter((riderId) => riderId !== id);
      }
      this.passengers.delete(id);
      this.onEvent(`已移除最早加入的乘客 #${id}（${this.describePhase(passenger)}）；已累積的時間與等候統計保留。`, "warning");
      return true;
    }

    describePhase(passenger) {
      if (passenger.phase === "waiting") return `在 ${BuildingSimulation.floorName(passenger.currentFloor)} 候車`;
      if (passenger.phase === "riding") return `搭乘電梯 ${passenger.elevator + 1}`;
      return `在 ${BuildingSimulation.floorName(passenger.currentFloor)} 停留`;
    }

    resetElevators() {
      for (const car of this.elevators) {
        car.floor = 0;
        car.targetFloor = -1;
        car.segmentProgress = 0;
        car.dwellRemaining = 0;
        for (const id of car.passengers) {
          const passenger = this.passengers.get(id);
          if (passenger) passenger.currentFloor = 0;
        }
      }
      this.onEvent("三台電梯已立即回到 1F。車內乘客、候車隊列和統計保留，原本的派遣與停靠時間已清除。", "warning");
    }

    tick() {
      ++this.time;
      this.advancePassengerTimers();
      this.advanceElevators();
      this.generateAutomaticPassengers();
      this.dispatchElevators();
      this.notify();
    }

    advancePassengerTimers() {
      for (const passenger of Array.from(this.passengers.values())) {
        if (passenger.phase === "waiting") {
          ++passenger.waitThisCall;
          ++passenger.lifetimeWaiting;
          ++this.totals.waiting;
        } else if (passenger.phase === "riding") {
          ++passenger.lifetimeRiding;
          ++this.totals.riding;
        } else {
          ++passenger.lifetimeStaying;
          ++this.totals.staying;
          if (--passenger.stayRemaining > 0) continue;

          const returningHome = Math.random() < 0.8;
          if (returningHome && passenger.currentFloor === 0) {
            this.passengers.delete(passenger.id);
            this.onEvent(`乘客 #${passenger.id} 已在 1F 完成停留並離開系統。`, "normal");
            continue;
          }
          if (returningHome) {
            passenger.destination = 0;
            passenger.returningHome = true;
          } else {
            passenger.destination = 1 + Math.floor(Math.random() * 10);
            passenger.returningHome = false;
          }
          this.enqueue(passenger);
        }
      }
    }

    hasDropOffAt(car, floor) {
      return car.passengers.some((id) => {
        const passenger = this.passengers.get(id);
        return passenger && passenger.destination === floor;
      });
    }

    serviceCurrentFloor(car) {
      car.targetFloor = -1;
      car.segmentProgress = 0;
      let alighted = 0;
      let boarded = 0;
      const remainingRiders = [];

      for (const id of car.passengers) {
        const passenger = this.passengers.get(id);
        if (!passenger) continue;
        if (passenger.destination !== car.floor) {
          remainingRiders.push(id);
          continue;
        }
        ++alighted;
        passenger.elevator = -1;
        passenger.currentFloor = car.floor;
        if (passenger.returningHome && car.floor === 0) {
          this.passengers.delete(id);
        } else {
          passenger.phase = "staying";
          passenger.stayRemaining = 20 + Math.floor(Math.random() * 81);
        }
      }
      car.passengers = remainingRiders;

      const queue = this.waitQueues[car.floor];
      while (queue.length > 0 && car.passengers.length < CAPACITY) {
        const id = queue.shift();
        const passenger = this.passengers.get(id);
        if (!passenger || passenger.phase !== "waiting") continue;
        passenger.phase = "riding";
        passenger.currentFloor = car.floor;
        passenger.elevator = car.id - 1;
        passenger.waitingSequence = 0;
        car.passengers.push(id);
        this.totals.boardedWait += passenger.waitThisCall;
        ++this.totals.boardings;
        ++boarded;
      }

      const peopleMoved = alighted + boarded;
      car.dwellRemaining = peopleMoved > 0 ? Math.max(2, Math.ceil(peopleMoved * 0.7)) : 0;
    }

    isAvailable(car) {
      return car.targetFloor < 0 && car.dwellRemaining === 0;
    }

    dispatchTo(car, targetFloor) {
      car.targetFloor = targetFloor;
      car.usage += (car.passengers.length + 3) * (targetFloor + 1);
      if (targetFloor === car.floor) this.serviceCurrentFloor(car);
    }

    nearestRiderDestination(car) {
      let selected = -1;
      let bestDistance = FLOOR_COUNT + 1;
      for (const id of car.passengers) {
        const passenger = this.passengers.get(id);
        if (!passenger) continue;
        const distance = Math.abs(passenger.destination - car.floor);
        if (distance < bestDistance || (distance === bestDistance && (selected < 0 || passenger.destination < selected))) {
          selected = passenger.destination;
          bestDistance = distance;
        }
      }
      return selected;
    }

    hasAssignedStop(floor) {
      return this.elevators.some((car) => {
        if (car.dwellRemaining > 0 && car.floor === floor) return true;
        if (car.targetFloor < 0) return false;
        const low = Math.min(car.floor, car.targetFloor);
        const high = Math.max(car.floor, car.targetFloor);
        return floor === car.targetFloor || (floor >= low && floor <= high && this.hasDropOffAt(car, floor));
      });
    }

    oldestWaitingFloor() {
      let selectedFloor = -1;
      let oldest = Infinity;
      for (let floor = 0; floor < FLOOR_COUNT; ++floor) {
        const queue = this.waitQueues[floor];
        if (queue.length === 0 || this.hasAssignedStop(floor)) continue;
        const passenger = this.passengers.get(queue[0]);
        if (passenger && passenger.waitingSequence < oldest) {
          oldest = passenger.waitingSequence;
          selectedFloor = floor;
        }
      }
      return selectedFloor;
    }

    chooseElevatorForCall(requestFloor) {
      let selected = -1;
      let bestDistance = Infinity;
      let bestUsage = Infinity;
      for (let index = 0; index < ELEVATOR_COUNT; ++index) {
        const car = this.elevators[index];
        if (!this.isAvailable(car)) continue;
        if (requestFloor === 0) {
          if (car.usage < bestUsage) {
            bestUsage = car.usage;
            selected = index;
          }
        } else {
          const distance = Math.abs(car.floor - requestFloor);
          if (distance < bestDistance) {
            bestDistance = distance;
            selected = index;
          }
        }
      }
      return selected;
    }

    dispatchElevators() {
      for (const car of this.elevators) {
        if (!this.isAvailable(car) || car.passengers.length === 0) continue;
        const destination = this.nearestRiderDestination(car);
        if (destination >= 0) this.dispatchTo(car, destination);
      }
      while (true) {
        const requestFloor = this.oldestWaitingFloor();
        if (requestFloor < 0) break;
        const elevatorIndex = this.chooseElevatorForCall(requestFloor);
        if (elevatorIndex < 0) break;
        this.dispatchTo(this.elevators[elevatorIndex], requestFloor);
      }
    }

    advanceElevators() {
      for (const car of this.elevators) {
        if (car.dwellRemaining > 0) {
          --car.dwellRemaining;
          continue;
        }
        if (car.targetFloor < 0) continue;

        if (++car.segmentProgress < 2) continue;
        car.segmentProgress = 0;
        if (car.floor < car.targetFloor) ++car.floor;
        else if (car.floor > car.targetFloor) --car.floor;
        for (const id of car.passengers) {
          const passenger = this.passengers.get(id);
          if (passenger) passenger.currentFloor = car.floor;
        }
        if (car.floor === car.targetFloor || this.hasDropOffAt(car, car.floor)) {
          this.serviceCurrentFloor(car);
        }
      }
    }

    generateAutomaticPassengers() {
      if (this.passengers.size >= POPULATION_LIMIT) return;
      const requested = Math.floor(Math.random() * 3);
      const actual = Math.min(requested, POPULATION_LIMIT - this.passengers.size);
      const arrivals = [];
      for (let index = 0; index < actual; ++index) {
        const id = this.nextPassengerId;
        if (this.addPassenger(0, 1 + Math.floor(Math.random() * (FLOOR_COUNT - 1)), "自動乘客")) {
          arrivals.push(`#${id} → ${BuildingSimulation.floorName(this.passengers.get(id).destination)}`);
        }
      }
      if (arrivals.length > 0) {
        this.events = this.events.filter((event) => !event.message.startsWith("自動乘客 #"));
        this.onEvent(`1F 自動新增 ${arrivals.length} 人：${arrivals.join("、")}`, "auto");
      }
    }

    getCounts() {
      const counts = { waiting: 0, riding: 0, staying: 0 };
      for (const passenger of this.passengers.values()) ++counts[passenger.phase];
      return counts;
    }

    stayingAtFloor(floor) {
      let count = 0;
      for (const passenger of this.passengers.values()) {
        if (passenger.phase === "staying" && passenger.currentFloor === floor) ++count;
      }
      return count;
    }
  }

  global.BuildingSimulation = BuildingSimulation;
})(window);
