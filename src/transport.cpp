#include "mega/world.hpp"
#include <algorithm>
#include <cmath>
namespace mega {
namespace {
bool usableLanding(const World &w, int floor) {
  if (floor < 0 || floor >= w.config.floors)
    return false;
  Vec3 at = w.liftDoor(floor);
  float edge = w.layout(floor).shaftWidth() + .15f;
  for (float x = edge; x <= at.x + .001f; x += .25f) {
    Vec3 here{x, at.y, at.z};
    if (!w.clearPosition(here) || w.structuralDangerAt(here) != 0)
      return false;
  }
  return w.clearPosition(at) && w.structuralDangerAt(at) == 0;
}
int nearestLanding(const World &w, const Facility &facility, int floor) {
  int best = -1;
  for (int stop : facility.stops)
    if (usableLanding(w, stop) && (best < 0 || std::abs(stop - floor) < std::abs(best - floor)))
      best = stop;
  return best;
}
Vec3 threshold(const World &w, float y) {
  return {w.liftHalfWidth() + .45f, y, 0};
}
std::array<Vec3, 4> boardingPath(const World &w, Vec3 landing, Vec3 seat) {
  return {landing, threshold(w, seat.y), {seat.x, seat.y, 0}, seat};
}
float boardingDistance(const std::array<Vec3, 4> &path) {
  return length(path[1] - path[0]) + length(path[2] - path[1]) + length(path[3] - path[2]);
}
bool clearLiftLeg(const World &w, Id rider, Vec3 from, Vec3 to) {
  return length(w.moveCapsule(rider, from, to - from) - to) < .04f;
}
} // namespace
void World::generateLifts() {
  for (auto &f : facilities)
    if (f.kind == FacilityKind::Elevator && !f.stops.empty() &&
        std::none_of(lifts.begin(), lifts.end(),
                     [&](const LiftCar &l) { return l.facility == f.id; })) {
      LiftCar l;
      l.id = Id(lifts.size());
      l.facility = f.id;
      l.y = l.startY = l.targetY = f.stops.front() * 3.f;
      l.doorsUntil = time;
      lifts.push_back(l);
      for (int stop : f.stops)
        invalidateGeometry(stop);
    }
}
Vec3 World::liftDoor(int floor) const {
  return {layout(floor).shaftWidth() + 2.2f, floor * 3.f, 0};
}
float World::liftHeight(Id id, double at) const {
  const auto &l = lifts.at(id);
  if (!l.moving || l.arriveAt <= l.departAt)
    return l.y;
  float t = std::clamp(float((at - l.departAt) / (l.arriveAt - l.departAt)), 0.f, 1.f);
  t = t * t * (3 - 2 * t);
  return l.startY + (l.targetY - l.startY) * t;
}
float World::liftHalfWidth() const { return Layout(config.layoutVersion).shaftWidth() - .3f; }
bool World::liftDoorsOpen(Id id) const {
  const auto &l = lifts.at(id);
  int floor = int(std::round(l.y / 3));
  const auto &stops = facilities[l.facility].stops;
  return !l.moving && std::abs(l.y - floor * 3.f) < .01f &&
         std::find(stops.begin(), stops.end(), floor) != stops.end() && usableLanding(*this, floor);
}
bool World::standingInLift(Id id, Id cabin) const {
  auto found = bodyPlatforms.find(id);
  return found != bodyPlatforms.end() && !found->second.freight && found->second.id == cabin &&
         found->second.offset == 0;
}
std::optional<Obstacle> World::liftLandingGate(int floor) const {
  bool served = false;
  for (const auto &l : lifts) {
    const auto &stops = facilities[l.facility].stops;
    if (std::find(stops.begin(), stops.end(), floor) == stops.end())
      continue;
    served = true;
    if (std::abs(l.y - floor * 3.f) < .01f && liftDoorsOpen(l.id))
      return std::nullopt;
  }
  if (!served)
    return std::nullopt;
  float x = layout().shaftWidth() + .05f, y = floor * 3.f;
  return Obstacle{{x - .06f, y, -1.6f}, {x + .06f, y + 2.5f, 1.6f}};
}
Vec3 World::liftPassengerPosition(Id id) const {
  const auto &l = lifts.at(residents.at(id).lift);
  for (auto &p : l.passengers)
    if (p.resident == id) {
      Vec3 seat = p.seat + Vec3{0, liftHeight(l.id), 0};
      float t = std::clamp(float((time - p.start) / std::max(.01, p.until - p.start)), 0.f, 1.f);
      if (p.viaThreshold && t > 0 && t < 1) {
        auto path = boardingPath(*this, p.from, seat);
        float distance = (p.exiting ? 1 - t : t) * boardingDistance(path);
        for (std::size_t i = 1; i < path.size(); ++i) {
          auto leg = path[i] - path[i - 1];
          float metres = length(leg);
          if (distance < metres)
            return path[i - 1] + leg * (distance / metres);
          distance -= metres;
        }
        return seat;
      }
      return p.exiting ? seat + (p.from - seat) * t : p.from + (seat - p.from) * t;
    }
  return residents.at(id).pos;
}
void World::cancelLift(Id id) {
  if (residents.at(id).lift != none)
    throw std::runtime_error("Wait for the lift to reach a landing");
  for (auto &l : lifts) {
    std::erase_if(l.calls, [&](const LiftCall &c) { return c.resident == id; });
    std::erase_if(l.passengers, [&](const LiftPassenger &p) { return p.resident == id; });
  }
  liftJourneys.erase(id);
}
bool World::planLift(Id id, Vec3 destination, TaskKind task, Id target) {
  auto &r = residents.at(id);
  Vec3 from = position(id);
  if (config.layoutVersion == 1 || r.medicalDuty != none || r.bodyCarrying != none ||
      task == TaskKind::Escort || task == TaskKind::Investigate ||
      std::abs(from.y - destination.y) < 24)
    return false;
  int floor = std::clamp(int(std::round(from.y / 3)), 0, config.floors - 1),
      goal = std::clamp(int(std::round(destination.y / 3)), 0, config.floors - 1);
  Id best = none;
  int start = 0, end = 0;
  float bestGain = 8;
  for (const auto &l : lifts) {
    const auto &f = facilities[l.facility];
    if (!operational(f.id) || !accessAllowed(id, f.id) || f.stops.size() < 2 ||
        l.calls.size() >= 64 ||
        (!f.whitelist.contains(id) && r.account != f.owner &&
         !(f.subscribers.contains(id) && f.subscribers.at(id) > time) &&
         accounts[r.account].balance < f.price))
      continue;
    bool paid = !f.whitelist.contains(id) && r.account != f.owner &&
                !(f.subscribers.contains(id) && f.subscribers.at(id) > time);
    auto plan = residentPlans.find(id);
    if (paid && plan != residentPlans.end()) {
      const auto &p = plan->second;
      if (r.automatic && p.plannedLeisure != none &&
          accounts[r.account].balance - f.price - facilities[p.plannedLeisure].price <
              householdReserve(id))
        continue;
      if (householdSupplyActive(p.supply)) {
        const auto &s = householdSupplies[p.supply];
        Money purchase = s.item == none && s.order == none ? productPrice(s.kind) + 200 : 0;
        if (f.price + purchase > s.budget - s.spent ||
            accounts[r.account].balance - f.price < householdReserve(id))
          continue;
      }
    }
    int a = nearestLanding(*this, f, floor), b = nearestLanding(*this, f, goal);
    if (a < 0 || b < 0)
      continue;
    float gain =
        std::abs(floor - goal) - std::abs(floor - a) - std::abs(goal - b) - std::abs(a - b) * .25f;
    gain -= float(l.calls.size()) * .4f;
    if (a != b && std::abs(floor - a) <= 12 && gain > bestGain) {
      best = l.id;
      start = a;
      end = b;
      bestGain = gain;
    }
  }
  if (best == none)
    return false;
  travel(id, liftDoor(start), TaskKind::LiftWait, best);
  liftJourneys[id] = {best, end, destination, task, target};
  return true;
}
void World::goByLift(Id id, Id cabin, int destination) {
  const auto &l = lifts.at(cabin);
  const auto &f = facilities[l.facility];
  int floor = int(std::round(position(id).y / 3));
  if (std::find(f.stops.begin(), f.stops.end(), destination) == f.stops.end() ||
      !usableLanding(*this, destination))
    throw std::runtime_error("Unserved lift destination");
  int start = nearestLanding(*this, f, floor);
  if (start < 0 || start == destination)
    throw std::runtime_error("Choose a different lift stop");
  if (standingInLift(id, cabin)) {
    requestLift(id, cabin, destination);
    return;
  }
  travel(id, liftDoor(start), TaskKind::LiftWait, cabin);
  liftJourneys[id] = {cabin, destination, liftDoor(destination), TaskKind::None, none};
}
void World::requestLift(Id id, Id cabin, int destination) {
  auto &r = residents.at(id);
  auto &l = lifts.at(cabin);
  if (looseBodies.contains(id))
    throw std::runtime_error("physics.error.airborne");
  auto &f = facilities[l.facility];
  int floor = int(std::round(position(id).y / 3));
  if (!r.alive || !r.present || r.lift != none || r.ambulance != none || r.carriedBy != none ||
      r.vehicle != none || r.surrendered || r.activity == Activity::Jailed ||
      r.activity == Activity::Escorted || inCustody(id) || !operational(f.id) ||
      !accessAllowed(id, f.id) || (!standingInLift(id, cabin) && !near(id, liftDoor(floor), 3)) ||
      floor == destination ||
      l.calls.size() >= 64 || std::find(f.stops.begin(), f.stops.end(), floor) == f.stops.end() ||
      std::find(f.stops.begin(), f.stops.end(), destination) == f.stops.end() ||
      !usableLanding(*this, floor) || !usableLanding(*this, destination))
    throw std::runtime_error("Reach a served lift landing and choose another stop");
  if (std::any_of(l.calls.begin(), l.calls.end(),
                  [&](const LiftCall &c) { return c.resident == id; }))
    return;
  if (!liftJourneys.contains(id))
    liftJourneys[id] = {cabin, destination, liftDoor(destination), TaskKind::None, none};
  clockOut(id);
  leaveQueue(id);
  r.pos = position(id);
  r.route.clear();
  ++r.routeVersion;
  r.activity = Activity::Queuing;
  r.task = TaskKind::None;
  l.calls.push_back({id, floor, destination, time});
  log("lift.called", id, l.facility);
}
void World::liftTick() {
  for (auto &l : lifts) {
    auto &f = facilities[l.facility];
    for (auto &b : remains)
      if (b.lift == l.id) {
        Vec3 previous = b.pos;
        b.pos.y = liftHeight(l.id);
        if (!l.moving || time >= l.arriveAt) {
          b.pos = accessible(liftDoor(int(std::round(liftHeight(l.id) / 3))) + Vec3{2, 0, 0});
          b.lift = none;
        }
        for (Id item : residents[b.resident].items)
          if (items[item].carrier == none && !items[item].consumed &&
              length(items[item].pos - previous) < 2)
            items[item].pos = items[item].pos + b.pos - previous;
        residents[b.resident].pos = b.pos;
      }
    if (l.moving) {
      if (time < l.arriveAt)
        continue;
      l.y = l.targetY;
      l.moving = false;
      l.doorsUntil = time + 4 * (1440 / config.dayMinutes);
    }
    int floor = int(std::round(l.y / 3));
    std::vector<std::pair<Id, LiftJourney>> completed;
    auto crossing = [&] {
      return std::any_of(l.passengers.begin(), l.passengers.end(),
                         [&](const LiftPassenger &p) { return p.until > time; });
    };
    for (auto it = l.passengers.begin(); it != l.passengers.end();) {
      auto &p = *it;
      auto &r = residents[p.resident];
      if (!r.alive || !r.present) {
        r.lift = none;
        liftJourneys.erase(r.id);
        it = l.passengers.erase(it);
        continue;
      }
      if (!usableLanding(*this, p.destination)) {
        p.exiting = false;
        p.start = p.until = time;
        p.from = p.seat + Vec3{0, l.y, 0};
        int alternative = nearestLanding(*this, f, p.destination);
        if (alternative < 0) {
          ++it;
          continue;
        }
        p.destination = alternative;
        liftJourneys.erase(r.id); // The old destination cannot resume from the diversion.
      }
      if (p.destination == floor && !p.exiting && !crossing()) {
        for (float z : {0.f, -.95f, .95f, -1.8f, 1.8f}) {
          Vec3 landing = liftDoor(floor) + Vec3{0, 0, z};
          auto path = boardingPath(*this, landing, p.seat + Vec3{0, l.y, 0});
          if (!clearPosition(landing) || structuralDangerAt(landing) != 0 ||
              !clearLiftLeg(*this, r.id, path[1], path[0]) ||
              !clearLiftLeg(*this, r.id, path[3], path[2]) ||
              !clearLiftLeg(*this, r.id, path[2], path[1]))
            continue;
          p.exiting = true;
          p.from = landing;
          p.start = time;
          p.viaThreshold = true;
          p.until = time + boardingDistance(path) / 1.6 * (1440 / config.dayMinutes);
          l.doorsUntil = std::max(l.doorsUntil, p.until + 30);
          break;
        }
      }
      if (p.exiting && time >= p.until) {
        r.pos = p.from;
        r.lift = none;
        r.activity = Activity::Idle;
        crowd.erase(r.id);
        if (auto found = liftJourneys.find(r.id); found != liftJourneys.end()) {
          const auto &j = found->second;
          if (j.task != TaskKind::None || length(j.goal - liftDoor(floor)) > .05f)
            completed.push_back({r.id, j});
        }
        liftJourneys.erase(r.id);
        it = l.passengers.erase(it);
        continue;
      }
      ++it;
    }
    for (auto &[id, j] : completed)
      try {
        travel(id, j.goal, j.task, j.target);
      } catch (const std::runtime_error &) {
        residents[id].activity = Activity::Idle;
      }
    // Advance each landing's physical line. The cabin waits for people to walk aboard.
    std::map<int, int> rows;
    for (auto it = l.calls.begin(); it != l.calls.end();) {
      auto call = *it;
      auto &r = residents[call.resident];
      if (!r.alive || !r.present || !liftJourneys.contains(r.id)) {
        it = l.calls.erase(it);
        continue;
      }
      if (!operational(f.id) || !usableLanding(*this, call.from) ||
          !usableLanding(*this, call.to) || time - call.called > 3 * 3600) {
        auto j = liftJourneys.at(r.id);
        liftJourneys.erase(r.id);
        r.pos = position(r.id);
        r.route.clear();
        r.activity = Activity::Idle;
        it = l.calls.erase(it);
        try {
          int destination = int(std::round(j.goal.y / 3));
          if (!layout(call.from).supported(r.pos) || !layout(destination).supported(j.goal))
            throw std::runtime_error("structure.error.route");
          routeTo(r.id, j.goal);
          r.task = j.task;
          r.target = j.target;
          r.activity = Activity::Walking;
          schedule(std::max(time + .01, r.route.back().time), EventKind::Arrive, r.id, none,
                   r.routeVersion);
        } catch (const std::runtime_error &) {
        }
        continue;
      }
      int row = rows[call.from]++;
      Vec3 here = position(r.id);
      bool inside = standingInLift(r.id, l.id);
      std::optional<Vec3> seat;
      if (call.from == floor && liftDoorsOpen(l.id) && !crossing() &&
          l.passengers.size() < std::size_t(f.stations) &&
          (inside || near(r.id, liftDoor(floor), 2.8f))) {
        for (int slot = 0; slot < 8; ++slot) {
          Vec3 at{-1.5f + (slot / 2) * .8f, l.y, slot % 2 == 0 ? -.98f : .98f};
          auto path = boardingPath(*this, here, at);
          bool clear = inside ? clearLiftLeg(*this, r.id, here, at) :
              clearLiftLeg(*this, r.id, path[0], path[1]) &&
              clearLiftLeg(*this, r.id, path[1], path[2]) &&
              clearLiftLeg(*this, r.id, path[2], path[3]);
          if (clear) {
            seat = at - Vec3{0, l.y, 0};
            break;
          }
        }
      }
      if (seat) {
        try {
          payLift(r.id, f.id, call.to);
        } catch (const std::runtime_error &) {
          liftJourneys.erase(r.id);
          r.activity = Activity::Idle;
          it = l.calls.erase(it);
          continue;
        }
        r.route.clear();
        ++r.routeVersion;
        r.lift = l.id;
        r.activity = Activity::Using;
        bodyPlatforms.erase(r.id);
        crowd.erase(r.id);
        LiftPassenger p;
        p.resident = r.id;
        p.destination = call.to;
        p.from = here;
        p.seat = *seat;
        p.start = time;
        p.viaThreshold = !inside;
        auto seatAt = p.seat + Vec3{0, l.y, 0};
        float distance = inside ? length(here - seatAt) :
                                  boardingDistance(boardingPath(*this, here, seatAt));
        p.until = time + distance / 1.6 * (1440 / config.dayMinutes);
        l.doorsUntil = std::max(l.doorsUntil, p.until + 30);
        l.passengers.push_back(p);
        it = l.calls.erase(it);
        continue;
      }
      if (!inside)
        try {
          Vec3 slot = accessible(liftDoor(call.from) + Vec3{.4f, 0, float(row) * .8f});
          if (!r.route.empty() && length(r.route.back().p - slot) <= .1f) {
            ++it;
            continue;
          }
          routeTo(r.id, slot);
        } catch (const std::runtime_error &) {
        }
      ++it;
    }
    if (time < l.doorsUntil || !operational(f.id))
      continue;
    if (std::any_of(l.passengers.begin(), l.passengers.end(),
                    [&](const LiftPassenger &p) { return p.destination == floor; }))
      continue;
    // A person who walked into the cabin can still choose and pay for a ride.
    // Keep the doors open while they are standing in the cabin without a booking.
    if (std::any_of(bodyPlatforms.begin(), bodyPlatforms.end(),
                    [&](const auto &entry) { return standingInLift(entry.first, l.id); }))
      continue;
    int destination = floor;
    for (auto &p : l.passengers)
      if (!p.exiting) {
        destination = p.destination;
        break;
      }
    if (destination == floor && !l.calls.empty())
      destination = l.calls.front().from;
    if (destination == floor)
      continue;
    l.startY = l.y;
    l.targetY = destination * 3.f;
    l.departAt = time;
    l.arriveAt = time + (std::abs(l.targetY - l.y) / 6 + 2) * (1440 / config.dayMinutes);
    l.moving = true;
  }
}
} // namespace mega
