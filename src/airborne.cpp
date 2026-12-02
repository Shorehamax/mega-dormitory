#include "mega/world.hpp"
#include <algorithm>
namespace mega {
namespace {
bool attached(const Resident &r) {
  return r.ladder >= 0 || r.vehicle != none || r.lift != none || r.ambulance != none ||
         r.carriedBy != none;
}
bool restrained(const Resident &r) {
  return r.activity == Activity::Jailed || r.activity == Activity::Restrained ||
         r.activity == Activity::Escorted;
}
bool physicsPending(const World &w) {
  return !w.looseBodies.empty() || !w.airborneRemains.empty() || !w.airborneItems.empty();
}
bool finite(Vec3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
bool withinFreightDeck(const RoadLink &road, Vec3 at) {
  return road.active && road.kind == RoadKind::FreightLift &&
         std::abs(at.x - road.pos.x) <= road.width / 2 &&
         std::abs(at.z - road.pos.z) <= road.length / 2;
}
} // namespace
std::optional<BodyPlatform> World::bodyPlatformAt(Vec3 feet) const {
  for (const auto &road : roads)
    if (withinFreightDeck(road, feet) && std::abs(feet.y - freightHeight(road.id)) < .01f)
      return BodyPlatform{road.id, true};
  if (std::abs(feet.z) >= LiftCar::halfDepth || std::abs(feet.x) >= liftHalfWidth())
    return std::nullopt;
  for (const auto &lift : lifts) {
    float level = liftHeight(lift.id);
    for (float offset : {0.f, LiftCar::roofHeight})
      if (std::abs(feet.y - level - offset) < .01f)
        return BodyPlatform{lift.id, false, offset};
  }
  return std::nullopt;
}
float World::bodyPlatformHeight(const BodyPlatform &contact, double at) const {
  return contact.freight ? freightHeight(contact.id, at)
                         : liftHeight(contact.id, at) + contact.offset;
}
void World::movePlatformRiders(double previous) {
  for (auto it = bodyPlatforms.begin(); it != bodyPlatforms.end();) {
    auto &[id, contact] = *it;
    auto &r = residents[id];
    if (!r.alive || !r.present || attached(r) || looseBodies.contains(id)) {
      it = bodyPlatforms.erase(it);
      continue;
    }
    if (!r.route.empty()) {
      auto underfoot = bodyPlatformAt(position(id));
      if (!underfoot || underfoot->id != contact.id || underfoot->freight != contact.freight) {
        it = bodyPlatforms.erase(it);
        continue;
      }
      double &doors = contact.freight ? roads[contact.id].doorsUntil : lifts[contact.id].doorsUntil;
      doors = std::max(doors, time + 60);
      ++it;
      continue;
    }
    if (contact.freight && !roads[contact.id].active) {
      r.pos = position(id);
      crowd.erase(id);
      looseBodies.try_emplace(id, LooseBody{{}, none, false, time});
      ensurePhysicsTick();
      it = bodyPlatforms.erase(it);
      continue;
    }
    auto at = position(id);
    bool within = contact.freight ? withinFreightDeck(roads[contact.id], at)
                                  : std::abs(at.x) < liftHalfWidth() &&
                                        std::abs(at.z) < LiftCar::halfDepth;
    if (!within || std::abs(at.y - bodyPlatformHeight(contact, previous)) > .04f) {
      it = bodyPlatforms.erase(it);
      continue;
    }
    r.pos.y = bodyPlatformHeight(contact, time);
    if (auto entry = crowd.find(id); entry != crowd.end())
      entry->second.pos.y = r.pos.y;
    ++it;
  }
  if (previous >= time || looseBodies.empty())
    return;
  for (auto it = looseBodies.begin(); it != looseBodies.end();) {
    Id id = it->first;
    auto state = it->second;
    auto &r = residents[id];
    ++it;
    if (!r.alive || !r.present || attached(r))
      continue;
    Vec3 feet = position(id);
    std::optional<BodyPlatform> hit;
    auto crosses = [&](BodyPlatform contact) {
      float before = bodyPlatformHeight(contact, previous), now = bodyPlatformHeight(contact, time);
      if (before <= feet.y && now > feet.y &&
          (!hit || now > bodyPlatformHeight(*hit, time)))
        hit = contact;
    };
    for (const auto &road : roads)
      if (road.moving && withinFreightDeck(road, feet))
        crosses({road.id, true});
    if (std::abs(feet.z) < LiftCar::halfDepth && std::abs(feet.x) < liftHalfWidth())
      for (const auto &lift : lifts)
        if (lift.moving) {
          crosses({lift.id, false});
          crosses({lift.id, false, LiftCar::roofHeight});
        }
    if (!hit)
      continue;
    double elapsed = (time - previous) / (1440 / config.dayMinutes);
    float y = bodyPlatformHeight(*hit, time);
    float impact = float((y - bodyPlatformHeight(*hit, previous)) / elapsed) - state.velocity.y;
    r.pos = {feet.x, y, feet.z};
    if (auto entry = crowd.find(id); entry != crowd.end())
      entry->second.pos = r.pos;
    clearPhysics(id);
    bodyPlatforms[id] = *hit;
    if (impact > 7)
      applyFall(id, impact, state.pusher, state.justified);
  }
}
void World::ensurePhysicsTick() {
  if (physicsPending(*this) && nextPhysicsAt < 0) {
    nextPhysicsAt = time + .02 * (1440 / config.dayMinutes);
    schedule(nextPhysicsAt, EventKind::PhysicsTick, 0);
  }
}
void World::clearPhysics(Id id) {
  looseBodies.erase(id);
  bodyPlatforms.erase(id);
  if (!physicsPending(*this))
    nextPhysicsAt = -1;
}
bool World::canStepBody(Id id) const {
  if (id < 0 || std::size_t(id) >= residents.size())
    return false;
  const auto &r = residents[id];
  return r.alive && r.present && !attached(r) && r.route.empty() && r.queuedAt == none &&
         (looseBodies.contains(id) || (!restrained(r) && r.medicalDuty == none)) &&
         (r.activity == Activity::Idle || r.activity == Activity::Fighting ||
          r.activity == Activity::Surrendered || restrained(r));
}
bool World::canControlBody(Id id) const {
  if (id < 0 || std::size_t(id) >= residents.size())
    return false;
  const auto &r = residents[id];
  auto state = looseBodies.find(id);
  return r.alive && r.present && !attached(r) && !restrained(r) && r.medicalDuty == none &&
         !r.surrendered && !inCustody(id) &&
         (state == looseBodies.end() || state->second.pusher == none);
}
std::optional<Body> World::stepControlledBody(Id id, Vec3 desired, float seconds, bool jump) {
  // Activity changes are ordinary gameplay; malformed numeric input is still an error.
  if (!finite(desired) || !std::isfinite(seconds) || seconds < 0 || seconds > .1f ||
      length(desired) > 100)
    throw std::runtime_error("physics.error.body");
  if (!canControlBody(id))
    return std::nullopt;
  auto &r = residents[id];
  if (length(desired) > .01f) {
    Vec3 actual = position(id);
    if (r.activity == Activity::Sleeping || personalUses.contains(id)) {
      stopPersonalUse(id);
      // Wake at the bed access point, but never snap an existing fall onto a floor.
      actual = looseBodies.contains(id) ? actual : accessible(actual);
      crowd.erase(id);
    }
    clockOut(id);
    leaveQueue(id);
    r.route.clear();
    r.pos = actual;
    if (auto body = crowd.find(id); body != crowd.end())
      body->second.pos = actual;
    ++r.routeVersion;
    r.task = TaskKind::None;
    r.target = none;
    r.activity = Activity::Idle;
  }
  // A queue reservation or a transport/task transition may outlive its visible activity label.
  if (r.activity != Activity::Idle || !canStepBody(id))
    return std::nullopt;
  return stepBody(id, desired, seconds, jump);
}
Body World::stepBody(Id id, Vec3 desired, float seconds, bool jump) {
  auto &r = residents.at(id);
  if (!canStepBody(id) || !finite(desired) || !std::isfinite(seconds) || seconds < 0 ||
      seconds > .1f || length(desired) > 100)
    throw std::runtime_error("physics.error.body");
  Body body;
  body.position = position(id);
  auto prior = looseBodies.find(id);
  LooseBody state;
  if (prior != looseBodies.end()) {
    state = prior->second;
    body.velocity = state.velocity;
  } else {
    body.grounded =
        std::abs(supportHeight(body.position, body.position.y + .02f, true) - body.position.y) < .025f;
    if (jump && !body.grounded)
      body.grounded = moveCapsule(id, body.position, {0, -.002f, 0}, true, true).y >
                      body.position.y - .001f;
  }
  if (jump && body.grounded)
    body.velocity.y = 4.5f;
  float impact = moveBody(id, body, desired, seconds);
  r.pos = body.position;
  if (auto near = crowd.find(id); near != crowd.end())
    near->second.pos = body.position;
  if (!body.grounded) {
    bodyPlatforms.erase(id);
    state.velocity = body.velocity;
    state.updated = time;
    looseBodies[id] = state;
    ensurePhysicsTick();
  } else {
    clearPhysics(id);
    if (auto contact = bodyPlatformAt(body.position))
      bodyPlatforms[id] = *contact;
    else
      bodyPlatforms.erase(id);
  }
  if (impact > 7)
    applyFall(id, impact, state.pusher, state.justified);
  if (r.alive && r.pos.y < -100) {
    Id carried = r.bodyCarrying;
    if (carried != none)
      loseRemains(carried);
    applyFall(id, 60, state.pusher, state.justified);
    for (Id b = 0; b < Id(remains.size()); ++b)
      if (remains[b].resident == id && !remains[b].cremated)
        loseRemains(b);
  }
  return body;
}

void World::startItemFall(Id id, float speed) {
  const auto &item = items.at(id);
  if (item.consumed || item.carrier != none || item.storedAt != none)
    return;
  airborneItems.try_emplace(id, FallingItem{speed, time});
  ensurePhysicsTick();
}

void World::releaseCollapsedSupport(int floor, DeckCut area) {
  float y = floor * 3.f;
  auto unsupported = [&](Vec3 at) {
    return std::abs(at.y - y) <= .25f && at.x >= area.x0 && at.x <= area.x1 &&
           at.z >= area.z0 && at.z <= area.z1 && supportHeight(at, at.y + .03f) < at.y - .05f;
  };
  for (auto &r : residents) {
    if (!r.alive || !r.present || attached(r) || looseBodies.contains(r.id) || climbing(r.id))
      continue;
    Vec3 at = position(r.id);
    if (!unsupported(at))
      continue;
    cancelLift(r.id);
    stopExtinguish(r.id);
    stopPersonalUse(r.id);
    clockOut(r.id);
    leaveQueue(r.id);
    if (r.opponent != none) {
      auto &other = residents[r.opponent];
      if (other.opponent == r.id) {
        other.opponent = none;
        if (other.activity == Activity::Fighting)
          other.activity = Activity::Idle;
      }
      r.opponent = none;
    }
    r.pos = at;
    r.route.clear();
    ++r.routeVersion;
    r.task = TaskKind::None;
    if (r.activity != Activity::Jailed)
      r.target = none;
    if (!restrained(r))
      r.activity = r.surrendered ? Activity::Surrendered : Activity::Idle;
    crowd.erase(r.id);
    looseBodies.try_emplace(r.id, LooseBody{{}, none, false, time});
    log("structure.occupant_falling", r.id);
  }
  for (auto &v : vehicles)
    if (!v.airborne && v.freightLift == none && unsupported(v.pos)) {
      if (v.towing != none) {
        vehicles[v.towing].towedBy = none;
        v.towing = none;
      }
      if (v.towedBy != none) {
        vehicles[v.towedBy].towing = none;
        v.towedBy = none;
      }
      v.road = none;
      v.airborne = true;
      v.verticalSpeed = 0;
      v.updatedAt = time;
    }
  for (Id id = 0; id < Id(remains.size()); ++id) {
    auto &body = remains[id];
    if (body.cremated || body.lost || body.carrier != none || body.storage != none ||
        body.ambulance != none || body.lift != none || !unsupported(body.pos))
      continue;
    if (body.worker != none) {
      auto &worker = residents[body.worker];
      if (worker.task == TaskKind::BodyPickup && worker.target == id)
        stopWalking(worker.id);
    }
    body.worker = body.destination = none;
    airborneRemains.try_emplace(id, LooseBody{{}, none, false, time});
  }
  std::set<Id> inbound;
  for (const auto &shipment : freight)
    if (shipment.readyAt > 0)
      inbound.insert(shipment.item);
  for (const auto &item : items)
    if (!item.consumed && item.carrier == none && item.storedAt == none &&
        !inbound.contains(item.id) && unsupported(item.pos))
      startItemFall(item.id);
  for (auto &work : structuralWorks)
    if ((work.state == StructuralState::Funded || work.state == StructuralState::Working) &&
        airborneItems.contains(work.material)) {
      work.supplied = false;
      work.attendance.clear();
    }
  for (auto &work : projects)
    if ((work.state == ProjectState::Funded || work.state == ProjectState::Working) &&
        airborneItems.contains(work.materialItem)) {
      work.materialsDelivered = false;
      work.workAt = -1;
    }
  for (auto &work : housingWorks)
    if ((work.state == ProjectState::Funded || work.state == ProjectState::Working) &&
        airborneItems.contains(work.material)) {
      work.supplied = false;
      work.workedAt = -1;
    }
  for (auto &work : expansions)
    if (!work.complete && airborneItems.contains(work.material)) {
      work.supplied = false;
      work.workAt = -1;
    }
  ensurePhysicsTick();
  ensureVehicleTick();
}

void World::physicsTick() {
  nextPhysicsAt = -1;
  std::vector<Id> ids;
  for (const auto &[id, state] : looseBodies) {
    (void)state;
    ids.push_back(id);
  }
  for (Id id : ids) {
    auto found = looseBodies.find(id);
    if (found == looseBodies.end())
      continue;
    auto state = found->second;
    auto &r = residents[id];
    if (!r.alive || !r.present || attached(r)) {
      clearPhysics(id);
      continue;
    }
    if (!r.route.empty() || r.queuedAt != none ||
        (r.activity != Activity::Idle && r.activity != Activity::Fighting &&
         r.activity != Activity::Surrendered && !restrained(r))) {
      // A deferred job/service callback cannot replace a physical fall with a static task.
      stopPersonalUse(id);
      clockOut(id);
      leaveQueue(id);
      r.route.clear();
      ++r.routeVersion;
      r.task = TaskKind::None;
      if (r.activity != Activity::Jailed)
        r.target = none;
      if (!restrained(r))
        r.activity = r.surrendered ? Activity::Surrendered : Activity::Idle;
      if (auto near = crowd.find(id); near != crowd.end())
        near->second.pos = r.pos;
    }
    if (id == physicsController && canControlBody(id)) {
      found->second.updated = time;
      continue;
    }
    float elapsed =
        std::clamp(float((time - state.updated) / (1440 / config.dayMinutes)), 0.f, .1f);
    stepBody(id, {state.velocity.x, 0, state.velocity.z}, elapsed);
  }
  std::vector<Id> bodies;
  for (const auto &[id, state] : airborneRemains) {
    (void)state;
    bodies.push_back(id);
  }
  for (Id id : bodies) {
    auto found = airborneRemains.find(id);
    if (found == airborneRemains.end())
      continue;
    auto &body = remains[id];
    if (body.lost || body.cremated || body.carrier != none || body.ambulance != none ||
        body.lift != none || body.storage != none) {
      airborneRemains.erase(id);
      continue;
    }
    auto &state = found->second;
    Body physical;
    physical.position = body.pos;
    physical.velocity = state.velocity;
    float dt = std::clamp(float((time - state.updated) / (1440 / config.dayMinutes)), 0.f, .1f);
    moveBody(body.resident, physical, {state.velocity.x, 0, state.velocity.z}, dt);
    body.pos = physical.position;
    state.velocity = physical.velocity;
    state.updated = time;
    if (body.pos.y < -100)
      loseRemains(id);
    else if (physical.grounded)
      airborneRemains.erase(id);
  }
  for (auto it = airborneItems.begin(); it != airborneItems.end();) {
    auto &[id, fall] = *it;
    auto &item = items[id];
    if (item.consumed || item.carrier != none || item.storedAt != none) {
      it = airborneItems.erase(it);
      continue;
    }
    float dt = std::clamp(float((time - fall.updated) / (1440 / config.dayMinutes)), 0.f, .1f);
    fall.updated = time;
    fall.speed += 9.81f * dt;
    float support = supportHeight(item.pos, item.pos.y + .001f);
    item.pos.y -= fall.speed * dt;
    bool landed = support > -9000 && item.pos.y <= support;
    if (landed)
      item.pos.y = support;
    if (landed || item.pos.y < -100) {
      float damage = landed ? std::clamp((fall.speed - 5) * .035f, 0.f, 1.f) : 1.f;
      it = airborneItems.erase(it);
      if (damage > 0) {
        item.durability = std::max(0.f, item.durability - damage);
        if (!landed && item.kind == ItemKind::Waste &&
            std::any_of(floorPlans.begin(), floorPlans.end(), [&](const FloorPlan &floor) {
              return std::any_of(floor.slabDebris.begin(), floor.slabDebris.end(),
                                 [&](const auto &entry) { return entry.second == id; });
            }))
          item.consumed = true;
        if (item.durability == 0) {
          item.askingPrice = 0;
          item.seller = none;
          itemOffers.erase(id);
          for (const auto &shipment : freight)
            if (!shipment.finished() && shipment.item == id) {
              ruinFreight(shipment.id, true);
              break;
            }
          if (item.order != none) {
            const auto &order = orders[item.order];
            if (order.state == OrderState::Waiting || order.state == OrderState::ToPickup)
              cancelOrder(order.id, order.buyer);
          }
          log("structure.item_ruined", none, id);
        }
      }
    } else {
      ++it;
    }
  }
  // stepBody may already schedule the next event; one marker suppresses stale ticks.
  if (!physicsPending(*this))
    nextPhysicsAt = -1;
  ensurePhysicsTick();
}
void World::loseRemains(Id id) {
  auto &body = remains.at(id);
  if (body.lost || body.cremated)
    return;
  for (Id actor : {body.worker, body.carrier})
    if (actor != none) {
      auto &r = residents.at(actor);
      if (r.bodyCarrying == id)
        r.bodyCarrying = none;
      if ((r.task == TaskKind::BodyPickup && r.target == id) ||
          (r.task == TaskKind::BodyDrop && actor == body.carrier)) {
        r.pos = position(actor);
        r.route.clear();
        ++r.routeVersion;
        r.task = TaskKind::None;
        r.target = none;
        if (r.alive)
          r.activity = Activity::Idle;
      }
    }
  airborneRemains.erase(id);
  if (!physicsPending(*this))
    nextPhysicsAt = -1;
  body.lost = true;
  body.carrier = body.worker = body.storage = body.destination = body.ambulance = body.lift = none;
  body.burnUntil = body.burnWorkedAt = -1;
  log("physics.body_lost", body.resident);
}
void World::shove(Id actor, Id victim) {
  auto &a = residents.at(actor);
  auto &v = residents.at(victim);
  if (actor == victim || !a.alive || !a.present || !v.alive || !v.present || attached(a) ||
      attached(v) || restrained(a) || restrained(v) || a.medicalDuty != none ||
      v.medicalDuty != none || a.surrendered || v.activity == Activity::Sleeping || time < a.nextHit ||
      a.energy < .08f || !near(actor, position(victim), 1.8f) || looseBodies.contains(actor))
    throw std::runtime_error("physics.error.shove");
  Vec3 direction = position(victim) - position(actor);
  direction.y = 0;
  if (length(direction) < .05f)
    throw std::runtime_error("physics.error.shove");
  bool helpless = v.surrendered;
  bool defense = !helpless && v.opponent == actor && v.activity == Activity::Fighting;
  bool enforcement =
      a.role == Role::Warden &&
      std::any_of(incidents.begin(), incidents.end(), [&](const Incident &c) {
        return canEnforce(c) && c.suspect == victim && c.kind != CrimeKind::QueueCutting;
      });
  bool justified =
      !helpless && (defense || enforcement) && v.lethalThreat && v.activity == Activity::Fighting;
  if (helpless)
    recordCrime(CrimeKind::ExcessiveForce, actor, victim);
  else if (!defense && !enforcement)
    recordCrime(CrimeKind::Assault, actor, victim);
  stopPersonalUse(actor);
  stopPersonalUse(victim);
  clockOut(actor);
  clockOut(victim);
  a.pos = position(actor);
  v.pos = position(victim);
  leaveQueue(actor);
  leaveQueue(victim);
  a.route.clear();
  v.route.clear();
  ++a.routeVersion;
  ++v.routeVersion;
  a.task = v.task = TaskKind::None;
  a.target = v.target = none;
  a.activity = Activity::Fighting;
  a.opponent = victim;
  a.nextHit = time + 20;
  a.lethalThreat = false;
  if (!helpless) {
    v.activity = v.aggression > .55f ? Activity::Fighting : Activity::Idle;
    v.opponent = v.aggression > .55f ? actor : none;
  }
  a.energy = std::max(0.f, a.energy - .06f);
  v.energy = std::max(0.f, v.energy - .03f);
  v.happiness = std::max(0.f, v.happiness - .08f);
  float power = std::clamp(2.5f + (a.strength - v.strength) * .035f, 1.2f, 5.5f);
  auto velocity = normalized(direction) * power;
  velocity.y = 1.7f;
  bodyPlatforms.erase(victim);
  looseBodies[victim] = {velocity, actor, justified, time};
  rememberEncounter(actor, victim, EncounterKind::Assault, -.05f, -.65f);
  ensurePhysicsTick();
  log("physics.shoved", actor, victim);
}
void World::validatePhysics() const {
  if (!std::isfinite(nextPhysicsAt) || nextPhysicsAt < -1 ||
      (nextPhysicsAt >= 0 && nextPhysicsAt < time) ||
      (!physicsPending(*this) && nextPhysicsAt != -1) ||
      (physicsPending(*this) && nextPhysicsAt < 0))
    throw std::runtime_error("Invalid physics scheduler");
  for (const auto &[id, state] : looseBodies) {
    if (id < 0 || std::size_t(id) >= residents.size() || !residents[id].alive ||
        !residents[id].present || !finite(state.velocity) || length(state.velocity) > 2000 ||
        !std::isfinite(state.updated) || state.updated < 0 || state.updated > time ||
        (state.pusher != none &&
         (state.pusher < 0 || std::size_t(state.pusher) >= residents.size())) ||
        !finite(residents[id].pos) || std::abs(residents[id].pos.x) > 1e6f ||
        std::abs(residents[id].pos.z) > 1e6f || residents[id].pos.y < -101 ||
        residents[id].pos.y > config.floors * 3.f + 5000)
      throw std::runtime_error("Invalid airborne body");
  }
  for (const auto &[id, contact] : bodyPlatforms) {
    if (id < 0 || std::size_t(id) >= residents.size() || !residents[id].alive ||
        !residents[id].present || looseBodies.contains(id) || contact.id < 0 ||
        (contact.freight
             ? std::size_t(contact.id) >= roads.size() ||
                   roads[contact.id].kind != RoadKind::FreightLift || contact.offset != 0
             : std::size_t(contact.id) >= lifts.size() ||
                   (contact.offset != 0 && contact.offset != LiftCar::roofHeight)))
      throw std::runtime_error("Invalid body platform contact");
  }
  for (const auto &[id, state] : airborneRemains) {
    if (id < 0 || std::size_t(id) >= remains.size() || remains[id].lost || remains[id].cremated ||
        remains[id].carrier != none || remains[id].worker != none || remains[id].storage != none ||
        remains[id].destination != none || remains[id].ambulance != none ||
        remains[id].lift != none || !finite(state.velocity) || length(state.velocity) > 2000 ||
        !std::isfinite(state.updated) || state.updated < 0 || state.updated > time ||
        !finite(remains[id].pos) || remains[id].pos.y < -101 ||
        remains[id].pos.y > config.floors * 3.f + 5000 ||
        (state.pusher != none &&
         (state.pusher < 0 || std::size_t(state.pusher) >= residents.size())))
      throw std::runtime_error("Invalid airborne remains");
  }
  for (const auto &[id, fall] : airborneItems)
    if (id < 0 || std::size_t(id) >= items.size() || !std::isfinite(fall.speed) ||
        fall.speed < 0 || fall.speed > 2000 || !std::isfinite(fall.updated) ||
        fall.updated < 0 || fall.updated > time)
      throw std::runtime_error("Invalid falling item");
  if (physicsPending(*this)) {
    auto copy = events;
    bool found = false;
    while (!copy.empty()) {
      auto event = copy.top();
      copy.pop();
      if (event.kind == EventKind::PhysicsTick && event.time == nextPhysicsAt) {
        found = true;
        break;
      }
    }
    if (!found)
      throw std::runtime_error("Missing physics event");
  }
}
} // namespace mega
