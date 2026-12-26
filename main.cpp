#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <iomanip>
#include <iostream>
#include <map>
#include <limits>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <conio.h>
#include <windows.h>
#else
#include <sys/select.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace {

constexpr int kFloorCount = 12;
constexpr int kElevatorCount = 3;
constexpr int kElevatorCapacity = 10;
constexpr int kPopulationLimit = 150;
constexpr int kTickMilliseconds = 1000;

const std::array<std::string, kFloorCount> kFloorNames = {
    "1F", "2F", "3F", "4F", "5F", "6F", "7F", "8F", "9F", "AF", "BF", "CF"};

enum class PassengerPhase { Waiting, Riding, Staying };

struct Passenger {
    int id = 0;
    int currentFloor = 0;
    int destination = 0;
    int elevator = -1;
    int stayRemaining = 0;
    bool returningHome = false;
    PassengerPhase phase = PassengerPhase::Waiting;
    std::uint64_t waitingSequence = 0;
    long long waitThisCall = 0;
    long long lifetimeWaiting = 0;
    long long lifetimeRiding = 0;
    long long lifetimeStaying = 0;
};

struct Elevator {
    int floor = 0;
    int targetFloor = -1;
    int segmentProgress = 0;
    int dwellRemaining = 0;
    long long usage = 0;
    std::vector<int> passengers;
};

std::string floorName(int floor) {
    if (floor < 0 || floor >= kFloorCount) {
        return "?";
    }
    return kFloorNames[static_cast<std::size_t>(floor)];
}

char passengerCountGlyph(std::size_t count) {
    if (count >= 10) {
        return 'A';
    }
    return static_cast<char>('0' + count);
}

class BuildingSimulation {
public:
    explicit BuildingSimulation(std::uint32_t seed) : random_(seed) {}

    void tick() {
        ++timeUnits_;
        advancePassengerTimers();
        advanceElevators();
        generateAutomaticPassengers();
        dispatchElevators();
    }

    void handleKey(char key) {
        const unsigned char raw = static_cast<unsigned char>(key);
        const char upper = static_cast<char>(std::toupper(raw));

        if (upper >= '1' && upper <= '9') {
            addManualPassenger(upper - '1');
        } else if (upper == 'A' || upper == 'B' || upper == 'C') {
            addManualPassenger(9 + (upper - 'A'));
        } else if (key == '-') {
            removeOldestPassenger();
        } else if (upper == 'R') {
            resetElevators();
        }
    }

    void render() const {
        std::cout << "\x1b[2J\x1b[H";
        std::cout << "==================== 大樓電梯模擬 ====================\n";
        std::cout << "時間單位: " << timeUnits_ << "  |  人數: " << passengers_.size() << "/"
                  << kPopulationLimit << "  |  每單位約 1 秒\n";
        std::cout << "操作: 1-9 / A-C 新增乘客   - 移除最早建立者   R 電梯回 1F   Q 離開\n\n";

        const Counts counts = countPassengers();
        std::cout << "乘客: 候車 " << counts.waiting << "  搭乘 " << counts.riding
                  << "  樓層停留 " << counts.staying << "\n";
        std::cout << "累計時間: 候車 " << totalWaitingUnits_ << "  搭乘 " << totalRidingUnits_
                  << "  樓層停留 " << totalStayingUnits_ << " (時間單位)\n";
        const double average = completedBoardings_ == 0
                                   ? 0.0
                                   : static_cast<double>(boardedWaitTotal_) /
                                         static_cast<double>(completedBoardings_);
        std::cout << "已完成搭乘呼叫: " << completedBoardings_
                  << "  其等待總和: " << boardedWaitTotal_
                  << "  平均等待: " << std::fixed << std::setprecision(2) << average
                  << " (時間單位/次)\n\n";

        std::cout << "                         大樓與電梯位置\n";
        std::cout << "樓層由下至上: 1F (GROUND 地面層) → 2F → 3F → 4F → 5F → 6F → 7F → 8F → 9F → AF → BF → CF\n";
        std::cout << "+------+-------+-------+-------+----------------+\n";
        std::cout << "| 樓層 | 電梯 1| 電梯 2| 電梯 3| 候車 / 樓層停留 |\n";
        std::cout << "+------+-------+-------+-------+----------------+\n";
        for (int floor = kFloorCount - 1; floor >= 0; --floor) {
            const std::string label = floor == 0 ? "1F GND" : floorName(floor);
            std::cout << "| " << std::setw(6) << label << "|";
            for (const Elevator& elevator : elevators_) {
                const std::string cell = elevator.floor == floor ? elevatorCell(elevator) : "       ";
                std::cout << std::setw(7) << cell << "|";
            }
            std::cout << " " << std::setw(3) << waitQueues_[static_cast<std::size_t>(floor)].size()
                      << " / " << std::setw(3) << stayingAtFloor(floor) << "          |\n";
        }
        std::cout << "+------+-------+-------+-------+----------------+\n";
        std::cout << "GROUND FLOOR / BUILDING BASE                         1F\n\n";

        for (int index = 0; index < kElevatorCount; ++index) {
            const Elevator& elevator = elevators_[static_cast<std::size_t>(index)];
            std::cout << "電梯 " << (index + 1) << ": " << floorName(elevator.floor)
                      << "  車內 " << passengerCountGlyph(elevator.passengers.size()) << "/10"
                      << "  使用量 " << elevator.usage << "  ";
            if (elevator.dwellRemaining > 0) {
                std::cout << "停留剩餘 " << elevator.dwellRemaining << " 單位";
            } else if (elevator.targetFloor >= 0) {
                std::cout << "前往 " << floorName(elevator.targetFloor)
                          << " (本層移動進度 " << elevator.segmentProgress << "/2)";
            } else {
                std::cout << "待命";
            }
            std::cout << "\n";
            if (elevator.passengers.empty()) {
                std::cout << "  車內乘客: 無\n";
            } else {
                std::cout << "  車內乘客:";
                for (int id : elevator.passengers) {
                    const auto found = passengers_.find(id);
                    if (found != passengers_.end()) {
                        const Passenger& passenger = found->second;
                        std::cout << " #" << id << "→" << floorName(passenger.destination)
                                  << " (搭乘 " << passenger.lifetimeRiding << ", 候車累計 "
                                  << passenger.lifetimeWaiting << ", 樓停累計 "
                                  << passenger.lifetimeStaying << ")";
                    }
                }
                std::cout << "\n";
            }
        }

        std::cout << "\n候車乘客 (依樓層 FIFO；括號內為本次已候車時間):\n";
        bool anyWaiting = false;
        for (int floor = 0; floor < kFloorCount; ++floor) {
            const auto& queue = waitQueues_[static_cast<std::size_t>(floor)];
            if (queue.empty()) {
                continue;
            }
            anyWaiting = true;
            std::cout << "  " << floorName(floor) << ":";
            for (int id : queue) {
                const auto found = passengers_.find(id);
                if (found != passengers_.end()) {
                    const Passenger& passenger = found->second;
                    std::cout << " #" << id << "→" << floorName(passenger.destination)
                              << "(" << passenger.waitThisCall << ")";
                }
            }
            std::cout << "\n";
        }
        if (!anyWaiting) {
            std::cout << "  無\n";
        }

        std::cout << "樓層停留乘客 (剩餘時間):\n";
        bool anyStaying = false;
        for (int floor = 0; floor < kFloorCount; ++floor) {
            bool printedFloor = false;
            for (const auto& entry : passengers_) {
                const Passenger& passenger = entry.second;
                if (passenger.phase != PassengerPhase::Staying || passenger.currentFloor != floor) {
                    continue;
                }
                if (!printedFloor) {
                    std::cout << "  " << floorName(floor) << ":";
                    printedFloor = true;
                    anyStaying = true;
                }
                std::cout << " #" << passenger.id << "(" << passenger.stayRemaining << ")";
            }
            if (printedFloor) {
                std::cout << "\n";
            }
        }
        if (!anyStaying) {
            std::cout << "  無\n";
        }

        if (notices_.empty()) {
            std::cout << "\n事件: 無\n";
        } else {
            std::cout << "\n事件:\n";
            for (const std::string& notice : notices_) {
                std::cout << "  " << notice << "\n";
            }
        }
        std::cout << std::flush;
    }

    void clearNotices() { notices_.clear(); }

private:
    struct Counts {
        int waiting = 0;
        int riding = 0;
        int staying = 0;
    };

    int randomInt(int minimum, int maximum) {
        std::uniform_int_distribution<int> distribution(minimum, maximum);
        return distribution(random_);
    }

    int randomDestination(int origin) {
        int destination = randomInt(0, kFloorCount - 2);
        if (destination >= origin) {
            ++destination;
        }
        return destination;
    }

    void enqueue(Passenger& passenger) {
        passenger.phase = PassengerPhase::Waiting;
        passenger.elevator = -1;
        passenger.waitThisCall = 0;
        passenger.waitingSequence = ++nextWaitingSequence_;
        waitQueues_[static_cast<std::size_t>(passenger.currentFloor)].push_back(passenger.id);
    }

    int createPassenger(int origin, int destination, const std::string& source) {
        Passenger passenger;
        passenger.id = nextPassengerId_++;
        passenger.currentFloor = origin;
        passenger.destination = destination;
        const int id = passenger.id;
        auto inserted = passengers_.emplace(id, passenger).first;
        enqueue(inserted->second);
        std::ostringstream message;
        message << source << " #" << id << ": " << floorName(origin) << " → "
                << floorName(destination);
        notices_.push_back(message.str());
        return id;
    }

    void addManualPassenger(int floor) {
        if (passengers_.size() >= kPopulationLimit) {
            notices_.push_back("人數已達 150，未新增乘客。");
            return;
        }
        createPassenger(floor, randomDestination(floor), "手動乘客");
    }

    void removeOldestPassenger() {
        if (passengers_.empty()) {
            notices_.push_back("目前沒有乘客可移除。");
            return;
        }
        auto oldest = passengers_.begin();
        const int id = oldest->first;
        const PassengerPhase phase = oldest->second.phase;
        const int floor = oldest->second.currentFloor;
        if (phase == PassengerPhase::Waiting) {
            auto& queue = waitQueues_[static_cast<std::size_t>(floor)];
            queue.erase(std::remove(queue.begin(), queue.end(), id), queue.end());
        } else if (phase == PassengerPhase::Riding && oldest->second.elevator >= 0) {
            auto& riders = elevators_[static_cast<std::size_t>(oldest->second.elevator)].passengers;
            riders.erase(std::remove(riders.begin(), riders.end(), id), riders.end());
        }
        passengers_.erase(oldest);
        notices_.push_back("已移除最早建立的乘客 #" + std::to_string(id) + "。");
    }

    void resetElevators() {
        for (Elevator& elevator : elevators_) {
            elevator.floor = 0;
            elevator.targetFloor = -1;
            elevator.segmentProgress = 0;
            elevator.dwellRemaining = 0;
            for (int id : elevator.passengers) {
                const auto found = passengers_.find(id);
                if (found != passengers_.end()) {
                    found->second.currentFloor = 0;
                }
            }
        }
        notices_.push_back("三台電梯已立即回到 1F；車內乘客保留，候車隊列保留，舊派遣與停留計時已清除。");
    }

    void advancePassengerTimers() {
        std::vector<int> passengersLeavingAtHome;
        for (auto& entry : passengers_) {
            Passenger& passenger = entry.second;
            if (passenger.phase == PassengerPhase::Waiting) {
                ++passenger.waitThisCall;
                ++passenger.lifetimeWaiting;
                ++totalWaitingUnits_;
            } else if (passenger.phase == PassengerPhase::Riding) {
                ++passenger.lifetimeRiding;
                ++totalRidingUnits_;
            } else {
                ++passenger.lifetimeStaying;
                ++totalStayingUnits_;
                --passenger.stayRemaining;
                if (passenger.stayRemaining <= 0) {
                    if (randomInt(0, 99) < 80) {
                        if (passenger.currentFloor == 0) {
                            notices_.push_back("乘客 #" + std::to_string(passenger.id) +
                                               " 已在 1F 完成停留並離開系統。");
                            passengersLeavingAtHome.push_back(passenger.id);
                        } else {
                            passenger.destination = 0;
                            passenger.returningHome = true;
                            enqueue(passenger);
                        }
                    } else {
                        passenger.destination = randomInt(1, 10);  // 2F through BF.
                        passenger.returningHome = false;
                        enqueue(passenger);
                    }
                }
            }
        }
        for (int id : passengersLeavingAtHome) {
            passengers_.erase(id);
        }
    }

    bool hasDropOffAt(const Elevator& elevator, int floor) const {
        for (int id : elevator.passengers) {
            const auto found = passengers_.find(id);
            if (found != passengers_.end() && found->second.destination == floor) {
                return true;
            }
        }
        return false;
    }

    void serviceCurrentFloor(Elevator& elevator) {
        elevator.targetFloor = -1;
        elevator.segmentProgress = 0;
        int alighted = 0;
        int boarded = 0;
        std::vector<int> ridersAfterStop;
        ridersAfterStop.reserve(elevator.passengers.size());

        for (int id : elevator.passengers) {
            auto found = passengers_.find(id);
            if (found == passengers_.end()) {
                continue;
            }
            Passenger& passenger = found->second;
            if (passenger.destination != elevator.floor) {
                ridersAfterStop.push_back(id);
                continue;
            }

            ++alighted;
            passenger.elevator = -1;
            passenger.currentFloor = elevator.floor;
            if (passenger.returningHome && elevator.floor == 0) {
                passengers_.erase(found);
            } else {
                passenger.phase = PassengerPhase::Staying;
                passenger.stayRemaining = randomInt(20, 100);
            }
        }
        elevator.passengers = std::move(ridersAfterStop);

        auto& queue = waitQueues_[static_cast<std::size_t>(elevator.floor)];
        while (!queue.empty() && elevator.passengers.size() < kElevatorCapacity) {
            const int id = queue.front();
            queue.pop_front();
            auto found = passengers_.find(id);
            if (found == passengers_.end() || found->second.phase != PassengerPhase::Waiting) {
                continue;
            }
            Passenger& passenger = found->second;
            passenger.phase = PassengerPhase::Riding;
            passenger.currentFloor = elevator.floor;
            passenger.elevator = static_cast<int>(&elevator - elevators_.data());
            passenger.waitingSequence = 0;
            elevator.passengers.push_back(id);
            boardedWaitTotal_ += passenger.waitThisCall;
            ++completedBoardings_;
            ++boarded;
        }

        const int peopleMoved = alighted + boarded;
        if (peopleMoved == 0) {
            elevator.dwellRemaining = 0;
        } else {
            const int roundedService = (7 * peopleMoved + 9) / 10;
            elevator.dwellRemaining = std::max(2, roundedService);
        }
    }

    bool isAvailable(const Elevator& elevator) const {
        return elevator.targetFloor < 0 && elevator.dwellRemaining == 0;
    }

    void dispatchTo(Elevator& elevator, int targetFloor) {
        elevator.targetFloor = targetFloor;
        elevator.usage += static_cast<long long>(elevator.passengers.size() + 3) *
                          static_cast<long long>(targetFloor + 1);
        if (targetFloor == elevator.floor) {
            serviceCurrentFloor(elevator);
        }
    }

    int nearestRiderDestination(const Elevator& elevator) const {
        int selected = -1;
        int bestDistance = kFloorCount + 1;
        for (int id : elevator.passengers) {
            const auto found = passengers_.find(id);
            if (found == passengers_.end()) {
                continue;
            }
            const int destination = found->second.destination;
            const int distance = std::abs(destination - elevator.floor);
            if (distance < bestDistance ||
                (distance == bestDistance && (selected < 0 || destination < selected))) {
                selected = destination;
                bestDistance = distance;
            }
        }
        return selected;
    }

    int oldestWaitingFloor() const {
        int selectedFloor = -1;
        std::uint64_t oldestSequence = UINT64_MAX;
        for (int floor = 0; floor < kFloorCount; ++floor) {
            const auto& queue = waitQueues_[static_cast<std::size_t>(floor)];
            if (queue.empty()) {
                continue;
            }

            // One elevator owns a request while it is travelling to that floor
            // or is already serving it. Also avoid sending a second car to a
            // floor where an approaching car will stop for a rider drop-off.
            bool alreadyAssigned = false;
            for (const Elevator& elevator : elevators_) {
                if (elevator.dwellRemaining > 0 && elevator.floor == floor) {
                    alreadyAssigned = true;
                    break;
                }
                if (elevator.targetFloor < 0) {
                    continue;
                }
                const int low = std::min(elevator.floor, elevator.targetFloor);
                const int high = std::max(elevator.floor, elevator.targetFloor);
                const bool isPlannedStop =
                    floor == elevator.targetFloor ||
                    (floor >= low && floor <= high && hasDropOffAt(elevator, floor));
                if (isPlannedStop) {
                    alreadyAssigned = true;
                    break;
                }
            }
            if (alreadyAssigned) {
                continue;
            }

            const auto found = passengers_.find(queue.front());
            if (found != passengers_.end() && found->second.waitingSequence < oldestSequence) {
                oldestSequence = found->second.waitingSequence;
                selectedFloor = floor;
            }
        }
        return selectedFloor;
    }

    int chooseElevatorForCall(int requestFloor) const {
        int selected = -1;
        int bestValue = std::numeric_limits<int>::max();
        long long bestUsage = std::numeric_limits<long long>::max();
        for (int index = 0; index < kElevatorCount; ++index) {
            const Elevator& elevator = elevators_[static_cast<std::size_t>(index)];
            if (!isAvailable(elevator)) {
                continue;
            }
            if (requestFloor == 0) {
                if (elevator.usage < bestUsage) {
                    bestUsage = elevator.usage;
                    selected = index;
                }
            } else {
                const int distance = std::abs(elevator.floor - requestFloor);
                if (distance < bestValue) {
                    bestValue = distance;
                    selected = index;
                }
            }
        }
        return selected;
    }

    void dispatchElevators() {
        for (Elevator& elevator : elevators_) {
            if (!isAvailable(elevator) || elevator.passengers.empty()) {
                continue;
            }
            const int destination = nearestRiderDestination(elevator);
            if (destination >= 0) {
                dispatchTo(elevator, destination);
            }
        }

        while (true) {
            const int requestFloor = oldestWaitingFloor();
            if (requestFloor < 0) {
                break;
            }
            const int elevatorIndex = chooseElevatorForCall(requestFloor);
            if (elevatorIndex < 0) {
                break;
            }
            dispatchTo(elevators_[static_cast<std::size_t>(elevatorIndex)], requestFloor);
        }
    }

    void advanceElevators() {
        for (Elevator& elevator : elevators_) {
            if (elevator.dwellRemaining > 0) {
                --elevator.dwellRemaining;
                continue;
            }
            if (elevator.targetFloor < 0) {
                continue;
            }

            ++elevator.segmentProgress;
            if (elevator.segmentProgress < 2) {
                continue;
            }
            elevator.segmentProgress = 0;
            if (elevator.floor < elevator.targetFloor) {
                ++elevator.floor;
            } else if (elevator.floor > elevator.targetFloor) {
                --elevator.floor;
            }
            for (int id : elevator.passengers) {
                const auto found = passengers_.find(id);
                if (found != passengers_.end()) {
                    found->second.currentFloor = elevator.floor;
                }
            }

            if (elevator.floor == elevator.targetFloor || hasDropOffAt(elevator, elevator.floor)) {
                serviceCurrentFloor(elevator);
            }
        }
    }

    void generateAutomaticPassengers() {
        if (passengers_.size() >= kPopulationLimit) {
            return;
        }
        const int requested = randomInt(0, 2);
        const int availableSlots = kPopulationLimit - static_cast<int>(passengers_.size());
        const int actual = std::min(requested, availableSlots);
        for (int index = 0; index < actual; ++index) {
            const int destination = randomInt(1, kFloorCount - 1);
            createPassenger(0, destination, "自動乘客");
        }
        if (actual > 0 && passengers_.size() == kPopulationLimit) {
            notices_.push_back("系統人數已達 150，自動新增已停止。");
        }
    }

    int stayingAtFloor(int floor) const {
        int count = 0;
        for (const auto& entry : passengers_) {
            const Passenger& passenger = entry.second;
            if (passenger.phase == PassengerPhase::Staying && passenger.currentFloor == floor) {
                ++count;
            }
        }
        return count;
    }

    Counts countPassengers() const {
        Counts counts;
        for (const auto& entry : passengers_) {
            switch (entry.second.phase) {
                case PassengerPhase::Waiting:
                    ++counts.waiting;
                    break;
                case PassengerPhase::Riding:
                    ++counts.riding;
                    break;
                case PassengerPhase::Staying:
                    ++counts.staying;
                    break;
            }
        }
        return counts;
    }

    std::string elevatorCell(const Elevator& elevator) const {
        char motion = '-';
        if (elevator.dwellRemaining > 0) {
            motion = '*';
        } else if (elevator.targetFloor > elevator.floor) {
            motion = '^';
        } else if (elevator.targetFloor >= 0 && elevator.targetFloor < elevator.floor) {
            motion = 'v';
        }
        std::string cell;
        cell += '[';
        cell += passengerCountGlyph(elevator.passengers.size());
        cell += motion;
        cell += ']';
        return cell;
    }

    std::mt19937 random_;
    std::map<int, Passenger> passengers_;
    std::array<Elevator, kElevatorCount> elevators_{};
    std::array<std::deque<int>, kFloorCount> waitQueues_{};
    std::vector<std::string> notices_;
    int nextPassengerId_ = 1;
    std::uint64_t nextWaitingSequence_ = 0;
    long long timeUnits_ = 0;
    long long totalWaitingUnits_ = 0;
    long long totalRidingUnits_ = 0;
    long long totalStayingUnits_ = 0;
    long long boardedWaitTotal_ = 0;
    long long completedBoardings_ = 0;
};

class TerminalKeyboard {
public:
    TerminalKeyboard() {
#ifdef _WIN32
        SetConsoleOutputCP(CP_UTF8);
        SetConsoleCP(CP_UTF8);
        outputHandle_ = GetStdHandle(STD_OUTPUT_HANDLE);
        if (outputHandle_ != INVALID_HANDLE_VALUE && GetConsoleMode(outputHandle_, &oldOutputMode_)) {
            restoreOutputMode_ = true;
            SetConsoleMode(outputHandle_, oldOutputMode_ | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
        }
#else
        if (isatty(STDIN_FILENO) != 0 && tcgetattr(STDIN_FILENO, &oldInputMode_) == 0) {
            termios raw = oldInputMode_;
            raw.c_lflag &= static_cast<tcflag_t>(~(ICANON | ECHO));
            raw.c_cc[VMIN] = 0;
            raw.c_cc[VTIME] = 0;
            if (tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0) {
                restoreInputMode_ = true;
            }
        }
#endif
    }

    ~TerminalKeyboard() {
#ifdef _WIN32
        if (restoreOutputMode_) {
            SetConsoleMode(outputHandle_, oldOutputMode_);
        }
#else
        if (restoreInputMode_) {
            tcsetattr(STDIN_FILENO, TCSANOW, &oldInputMode_);
        }
#endif
    }

    bool poll(char& key) {
#ifdef _WIN32
        if (_kbhit() == 0) {
            return false;
        }
        const int value = _getch();
        if (value == 0 || value == 224) {
            if (_kbhit() != 0) {
                _getch();
            }
            return false;
        }
        key = static_cast<char>(value);
        return true;
#else
        fd_set inputSet;
        FD_ZERO(&inputSet);
        FD_SET(STDIN_FILENO, &inputSet);
        timeval timeout{};
        const int ready = select(STDIN_FILENO + 1, &inputSet, nullptr, nullptr, &timeout);
        if (ready <= 0) {
            return false;
        }
        char value = 0;
        if (read(STDIN_FILENO, &value, 1) != 1) {
            return false;
        }
        key = value;
        return true;
#endif
    }

private:
#ifdef _WIN32
    HANDLE outputHandle_ = INVALID_HANDLE_VALUE;
    DWORD oldOutputMode_ = 0;
    bool restoreOutputMode_ = false;
#else
    termios oldInputMode_{};
    bool restoreInputMode_ = false;
#endif
};

}  // namespace

int main(int argc, char* argv[]) {
    std::uint32_t seed = std::random_device{}();
    for (int index = 1; index < argc; ++index) {
        const std::string argument = argv[index];
        if (argument == "--seed" && index + 1 < argc) {
            try {
                seed = static_cast<std::uint32_t>(std::stoul(argv[++index]));
            } catch (const std::exception&) {
                std::cerr << "--seed 後請提供有效的非負整數。\n";
                return 1;
            }
        } else {
            std::cerr << "用法: FinalB [--seed 整數]\n";
            return 1;
        }
    }

    BuildingSimulation simulation(seed);
    TerminalKeyboard keyboard;
    bool running = true;
    simulation.render();

    auto nextTick = std::chrono::steady_clock::now() + std::chrono::milliseconds(kTickMilliseconds);
    while (running) {
        char key = 0;
        bool changed = false;
        while (keyboard.poll(key)) {
            const char upper = static_cast<char>(std::toupper(static_cast<unsigned char>(key)));
            if (upper == 'Q') {
                running = false;
                break;
            }
            simulation.handleKey(key);
            changed = true;
        }
        if (!running) {
            break;
        }
        if (changed) {
            simulation.render();
        }

        const auto now = std::chrono::steady_clock::now();
        if (now >= nextTick) {
            simulation.tick();
            simulation.render();
            simulation.clearNotices();
            nextTick = std::chrono::steady_clock::now() + std::chrono::milliseconds(kTickMilliseconds);
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }

    std::cout << "\x1b[0m\n模擬已結束。\n";
    return 0;
}


