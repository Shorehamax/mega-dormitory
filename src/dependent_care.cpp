#include "mega/world.hpp"
#include <cmath>
#include <limits>

namespace mega {
namespace {
bool careService(FacilityKind kind) {
  return kind == FacilityKind::Food || kind == FacilityKind::Cafe ||
         kind == FacilityKind::Water || kind == FacilityKind::Infirmary ||
         kind == FacilityKind::Toilet || kind == FacilityKind::Shower ||
         kind == FacilityKind::School;
}
bool canAttend(const World &w, Id id) {
  const auto &r = w.residents[id];
  return r.alive && r.present && !r.leaving && !r.surrendered && !w.inCustody(id) &&
         r.activity != Activity::Fighting && r.vehicle == none && r.lift == none &&
         r.ambulance == none && r.carriedBy == none && r.medicalDuty == none &&
         r.carrying == none && r.bodyCarrying == none && !w.looseBodies.contains(id);
}
bool safeBed(const World &w, Id id) {
  Vec3 spot = w.homePosition(id);
  return w.housing[id].active && w.dangerAt(spot) <= .02f &&
         std::abs(w.supportHeight(spot, spot.y + .15f) - spot.y) <= .15f;
}
} // namespace

void World::setDependentFunding(Id guardian, Id child, bool enabled) {
  if (guardian == none || guardianOf(child) != guardian)
    throw std::runtime_error("family.error.guardian");
  lives.at(child).careSponsor = enabled ? guardian : none;
}

Money World::dependentFunds(Id guardian, Id child) const {
  if (guardian == none || guardianOf(child) != guardian)
    return -1;
  const auto &adult = residents[guardian];
  if ((!adult.automatic && lives.at(child).careSponsor != guardian) ||
      adult.surrendered || inCustody(guardian))
    return -1;
  return std::max<Money>(0, accounts[adult.account].balance - householdReserve(guardian));
}

Id World::servicePayer(Id child, Id facility, Money price, bool escortedPlan,
                       Id requiredSponsor) const {
  const auto &r = residents[child];
  const auto &f = facilities[facility];
  if (r.age >= 18 || !careService(f.kind))
    return r.age >= 6 && requiredSponsor == none && accounts[r.account].balance >= price ? child
                                                                                       : none;
  Id guardian = guardianOf(child);
  if (r.age < 6) {
    if (guardian == none || f.kind == FacilityKind::School)
      return none;
    if (!escortedPlan) {
      const auto &life = lives.at(child);
      const auto &adult = residents[guardian];
      if (life.careEscort != guardian || life.careBed || !life.careStarted ||
          life.careDestination != facility || life.careUntil < time ||
          adult.task != TaskKind::DependentVisit || adult.target != child ||
          adult.activity != Activity::Idle || !canAttend(*this, guardian) ||
          !near(guardian, f.pos, 15) ||
          std::abs(position(guardian).y - f.pos.y) > .6f)
        return none;
    }
  }
  Money balance = accounts[r.account].balance;
  if (requiredSponsor == none && balance >= price)
    return child;
  if ((requiredSponsor == none || requiredSponsor == guardian) &&
      dependentFunds(guardian, child) >= price)
    return guardian;
  return none;
}

void World::startDependentVisit(Id guardian, Id child) {
  auto &life = lives.at(child);
  auto &adult = residents.at(guardian);
  auto &r = residents.at(child);
  if (guardianOf(child) != guardian || life.careEscort != none || !canAttend(*this, guardian) ||
      !canAttend(*this, child) || adult.activity != Activity::Idle || !adult.route.empty() ||
      adult.task == TaskKind::DependentVisit || adult.queuedAt != none ||
      (r.activity != Activity::Idle && r.activity != Activity::Sleeping) ||
      r.queuedAt != none || !r.route.empty() || personalUses.contains(guardian))
    throw std::runtime_error("family.care_unavailable");

  Id destination = none;
  if (r.age < 6) {
    for (auto [due, kind] : {
             std::pair{r.thirst > .75f, FacilityKind::Water},
             {r.health < 70, FacilityKind::Infirmary},
             {r.hunger > .55f, FacilityKind::Food},
             {r.thirst > .53f, FacilityKind::Water},
             {r.bladder > .83f, FacilityKind::Toilet},
             {r.hygiene < .27f, FacilityKind::Shower}}) {
      if (due)
        destination = serviceChoice(child, kind, true);
      if (destination != none)
        break;
    }
  }
  const bool bed = destination == none;
  if (bed) {
    Id home = residentHomes[child];
    if (home != none && (r.age >= 6 || !safeBed(*this, home) ||
                         (r.energy >= .35f && !sleepTime(child)) ||
                         near(child, homePosition(home), .8f)))
      throw std::runtime_error("family.care_no_service");
    destination = home;
    if (home == none) {
      Money funds = dependentFunds(guardian, child);
      if (funds < 0)
        throw std::runtime_error("family.care_no_funds");
      int floor = int(std::round(position(child).y / 3));
      float best = std::numeric_limits<float>::infinity();
      for (auto row = floorHomes.lower_bound(floor - 2);
           row != floorHomes.end() && row->first <= floor + 2; ++row)
        for (Id candidate : row->second) {
          const auto &unit = housing[candidate];
          if (!unit.active || unit.tenant != none || unit.rent > funds)
            continue;
          float distance = length(homePosition(candidate) - position(child)) +
                           30.f * std::abs(unit.floor - floor);
          if (distance >= best || !safeBed(*this, candidate) ||
              std::any_of(housingWorks.begin(), housingWorks.end(), [&](const HousingWork &p) {
                return p.home == candidate && p.kind == HousingWorkKind::RemoveBed &&
                       (p.state == ProjectState::Funded || p.state == ProjectState::Working);
              }))
            continue;
          destination = candidate;
          best = distance;
        }
    }
    if (destination == none)
      throw std::runtime_error("family.care_no_bed");
  }
  Vec3 rendezvous = position(child);
  if (dangerAt(rendezvous) > .02f || length(position(guardian) - rendezvous) > 140)
    throw std::runtime_error("family.care_unavailable");
  if (!near(guardian, rendezvous, 2.f) ||
      !lineOfSight(position(guardian) + Vec3{0, 1.4f, 0}, rendezvous + Vec3{0, .8f, 0}))
    travel(guardian, rendezvous, TaskKind::DependentVisit, child);
  else {
    adult.task = TaskKind::DependentVisit;
    adult.target = child;
  }
  life.careEscort = guardian;
  life.careDestination = destination;
  life.careBed = bed;
  life.careUntil = time + 3 * 3600;
  log("family.care_started", child, guardian);
  advanceDependentVisit(child);
}

void World::endDependentVisit(Id child) {
  auto &life = lives.at(child);
  Id guardian = life.careEscort;
  if (guardian == none)
    return;
  Id destination = life.careDestination;
  bool bed = life.careBed;
  life.careEscort = life.careDestination = none;
  life.careBed = life.careStarted = false;
  life.careUntil = 0;
  life.careRetryAt = time + 600;
  if (residents[guardian].task == TaskKind::DependentVisit && residents[guardian].target == child)
    stopWalking(guardian);
  if (residents[child].task == TaskKind::DependentWalk)
    stopWalking(child);
  if (!bed && residents[child].queuedAt == destination)
    leaveQueue(child);
}

void World::advanceDependentVisit(Id child) {
  auto &life = lives.at(child);
  Id guardian = life.careEscort;
  if (guardian == none)
    return;
  auto &adult = residents[guardian];
  auto &r = residents[child];
  Id destination = life.careDestination;
  bool bed = life.careBed;
  if (guardianOf(child) != guardian || !canAttend(*this, guardian) ||
      !canAttend(*this, child) || adult.task != TaskKind::DependentVisit || adult.target != child ||
      time >= life.careUntil || (!bed && (r.age >= 6 || !operational(destination))) ||
      (bed && (!safeBed(*this, destination) ||
               (housing[destination].tenant != none && housing[destination].tenant != child) ||
               (residentHomes[child] != none && residentHomes[child] != destination))) ||
      (adult.automatic && (adult.thirst > .95f || adult.hunger > 1.05f || adult.health < 65))) {
    endDependentVisit(child);
    return;
  }
  if (!adult.route.empty() || !r.route.empty() || r.queuedAt != none)
    return;
  try {
    if (!life.careStarted) {
      if (!near(guardian, position(child), 2.5f) ||
          !lineOfSight(position(guardian) + Vec3{0, 1.4f, 0},
                       position(child) + Vec3{0, .8f, 0})) {
        endDependentVisit(child);
        return;
      }
      Vec3 goal = bed ? accessible(homePosition(destination)) : serviceApproach(destination);
      if (bed && length(goal - homePosition(destination)) > 2.f)
        throw std::runtime_error("family.care_no_bed");
      if (r.age < 6 && r.automatic) {
        // Give the guardian a separate standing spot so the pair can both arrive.
        Vec3 adultGoal = goal;
        for (int direction = 0; direction < 8; ++direction) {
          float angle = direction * .785398f;
          Vec3 spot = goal + Vec3{std::cos(angle), 0, std::sin(angle)} * 1.2f;
          if (clearPosition(spot) && dangerAt(spot) <= .02f &&
              (!bed || length(spot - homePosition(destination)) <= 2.5f)) {
            adultGoal = spot;
            break;
          }
        }
        if (length(adultGoal - goal) < .5f)
          throw std::runtime_error("family.care_unavailable");
        walkingRoute(child, position(child), goal);
        walkingRoute(guardian, position(guardian), adultGoal);
        travel(child, goal, TaskKind::DependentWalk, guardian);
        travel(guardian, adultGoal, TaskKind::DependentVisit, child);
      } else {
        travel(guardian, goal, TaskKind::DependentVisit, child);
      }
      life.careStarted = true;
      return;
    }
    if (bed) {
      if (r.age < 6 && r.automatic && !near(child, homePosition(destination), 2.f)) {
        endDependentVisit(child);
        return;
      }
      if (residentHomes[child] == none)
        rentDependentHome(guardian, child, destination);
      if (r.age < 6 && r.automatic) {
        r.pos = homePosition(destination);
        crowd.erase(child);
        r.activity = Activity::Sleeping;
      }
      log("family.care_housed", child, guardian);
      endDependentVisit(child);
      return;
    }
    if (servicePayer(child, destination, facilities[destination].price) == none) {
      endDependentVisit(child);
      return;
    }
    if (!near(child, facilities[destination].pos, 3) && !atServiceEntrance(child, destination)) {
      if (r.automatic)
        travel(child, serviceApproach(destination), TaskKind::DependentWalk, guardian);
      return;
    }
    joinQueue(child, destination);
  } catch (const std::runtime_error &) {
    endDependentVisit(child);
  }
}

bool World::dependentCareDecision(Id child) {
  auto &life = lives.at(child);
  if (life.careEscort != none) {
    advanceDependentVisit(child);
    return life.careEscort != none;
  }
  const auto &r = residents[child];
  if (time < life.careRetryAt ||
      (r.age >= 6 && (residentHomes[child] != none || (!sleepTime(child) && r.energy >= .35f))))
    return false;
  Id guardian = guardianOf(child);
  if (guardian == none)
    return false;
  const auto &adult = residents[guardian];
  if (!adult.automatic || sleepTime(guardian) || onShift(guardian) || adult.thirst > .75f ||
      adult.hunger > .85f || adult.health < 70 || adult.energy < .25f)
    return false;
  auto requests = householdSupplyIndex.find(householdOf(child));
  if (r.thirst < .75f && requests != householdSupplyIndex.end() &&
      std::any_of(requests->second.begin(), requests->second.end(), [&](Id id) {
        const auto &s = householdSupplies[id];
        return s.recipient == child && householdSupplyActive(id) &&
               (s.kind == ItemKind::Medicine || s.kind == ItemKind::Food) &&
               (s.buyer != none || time - s.created < 1800);
      }))
    return false;
  try {
    startDependentVisit(guardian, child);
    return life.careEscort != none;
  } catch (const std::runtime_error &) {
    life.careRetryAt = time + 600;
    return false;
  }
}

std::string World::dependentCareStatus(Id child) const {
  const auto &life = lives.at(child);
  if (life.formerGuardian != none)
    return life.successor == none ? "family.guardianship_vacant" : "family.successor_en_route";
  Id guardian = guardianOf(child);
  if (guardian == none)
    return life.guardian == none ? "family.no_guardian" : "family.guardian_unavailable";
  if (!canAttend(*this, guardian))
    return "family.guardian_unavailable";
  if (life.careEscort != none)
    return life.careBed ? "family.care_bed_trip" : "family.care_service_trip";
  if (residentHomes[child] == none)
    return "family.care_no_bed";
  if (dependentFunds(guardian, child) <= 0)
    return "family.care_no_funds";
  return "family.waiting_care";
}
} // namespace mega
