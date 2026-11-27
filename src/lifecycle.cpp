#include "mega/world.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <deque>

namespace mega {
namespace {
constexpr double day = 86400, year = 365 * day;
bool available(const World &w, Id actor) {
  const auto &r = w.residents.at(actor);
  return r.alive && r.present && !r.leaving && r.age >= 18 && !r.surrendered &&
         !w.inCustody(actor) && !w.looseBodies.contains(actor) && r.vehicle == none &&
         r.lift == none && r.ambulance == none && r.carriedBy == none &&
         r.activity != Activity::Sleeping && r.activity != Activity::Fighting;
}
bool meeting(const World &w, Id a, Id b) {
  return available(w, a) && available(w, b) && w.near(a, w.position(b), 2.5f) &&
         w.lineOfSight(w.position(a) + Vec3{0, 1.4f, 0}, w.position(b) + Vec3{0, 1.4f, 0});
}
void clearGuardianOffer(LifeState &life) {
  life.guardianOfferedBy = life.guardianCandidate = none;
  life.guardianOfferUntil = 0;
}
bool guardianMeeting(const World &w, Id guardian, Id child, Id candidate) {
  const auto &dependent = w.residents.at(child);
  return meeting(w, guardian, candidate) && dependent.alive && dependent.present &&
         !dependent.leaving && dependent.lift == none && dependent.vehicle == none &&
         dependent.ambulance == none && dependent.carriedBy == none &&
         !w.looseBodies.contains(child) && w.near(guardian, w.position(child), 2.5f) &&
         w.near(candidate, w.position(child), 2.5f) &&
         w.lineOfSight(w.position(candidate) + Vec3{0, 1.3f, 0},
                       w.position(child) + Vec3{0, .7f, 0});
}
} // namespace
NeedRates needRates(int age) {
  if (age < 6)
    return {.062f, .08f, .055f, .05f, .19f};
  if (age < 13)
    return {.052f, .068f, .042f, .038f, .15f};
  if (age < 18)
    return {.052f, .065f, .037f, .035f, .13f};
  if (age >= 70)
    return {.042f, .068f, .042f, .035f, .15f};
  return {};
}
void setAgeSleepSchedule(Resident &r) {
  r.routine.sleepStart = r.age < 6 ? 20 : r.age < 13 ? 21 : r.age < 18 ? 22 : 23;
  r.routine.sleepHours = r.age < 6 ? 12 : r.age < 13 ? 10 : r.age < 18 ? 9 : 8;
}
Id World::guardianOf(Id child) const {
  const auto &r = residents.at(child);
  if (r.age >= 18 || !r.alive || !r.present || r.leaving)
    return none;
  auto eligible = [&](Id id) {
    return id >= 0 && std::size_t(id) < residents.size() && residents[id].age >= 18 &&
           residents[id].alive && residents[id].present && !residents[id].leaving;
  };
  auto life = lives.find(child);
  if (life != lives.end() && life->second.guardian != none)
    return eligible(life->second.guardian) ? life->second.guardian : none;
  Id group = householdOf(child);
  if (group != none) {
    auto carer = households[group].dependents.find(child);
    if (carer != households[group].dependents.end() && eligible(carer->second))
      return carer->second;
  }
  if (life != lives.end())
    for (Id parent : {life->second.mother, life->second.father})
      if (eligible(parent))
        return parent;
  return none;
}
void World::offerGuardianship(Id guardian, Id child, Id candidate) {
  if (guardian == candidate || guardianOf(child) != guardian ||
      !guardianMeeting(*this, guardian, child, candidate) ||
      trust(guardian, candidate) < .5f || trust(candidate, guardian) < .5f)
    throw std::runtime_error("family.error.guardian");
  auto &life = lives.at(child);
  life.guardianOfferedBy = guardian;
  life.guardianCandidate = candidate;
  life.guardianOfferUntil = time + day;
  if (residents[candidate].automatic && residents[candidate].personality.generosity >= .6f &&
      considerChoice(candidate, guardian, ChoiceKind::Cooperate).willing)
    acceptGuardianship(candidate, child);
}
void World::acceptGuardianship(Id candidate, Id child) {
  auto &life = lives.at(child);
  Id prior = life.guardianOfferedBy;
  if (prior == none || life.guardianCandidate != candidate || life.guardianOfferUntil < time ||
      guardianOf(child) != prior || !guardianMeeting(*this, prior, child, candidate) ||
      trust(prior, candidate) < .5f || trust(candidate, prior) < .5f)
    throw std::runtime_error("family.error.guardian");
  endDependentVisit(child);
  life.careSponsor = none;
  life.guardian = candidate;
  clearGuardianOffer(life);
  Id group = householdOf(child);
  if (group != none) {
    auto &agreements = households[group].dependents;
    if (auto entry = agreements.find(child); entry != agreements.end()) {
      if (householdOf(candidate) == group)
        entry->second = candidate;
      else
        agreements.erase(entry);
    }
  }
  log("family.guardian_changed", child, candidate);
}
void World::rebuildLifecycle() {
  for (auto &r : residents) {
    if (r.sex == -1)
      r.sex = 1 - r.id % 2;
    if (!lives.contains(r.id)) {
      LifeState life;
      life.born = time - r.age * year;
      life.wantsChildren = r.automatic;
      lives.emplace(r.id, life);
    }
  }
  // Old browser saves can contain a dead partner or an unfulfilled pregnancy.
  // End the active commitment; never erase the permanent parent identities.
  for (auto &[actor, life] : lives) {
    if (actor < 0 || std::size_t(actor) >= residents.size())
      throw std::runtime_error("family.error.state");
    const auto &r = residents[actor];
    if (!r.alive || !r.present) {
      if (auto p = lives.find(life.partner); p != lives.end() && p->second.partner == actor)
        p->second.partner = none;
      life.partner = none;
      life.proposedBy = none;
      life.proposalUntil = 0;
      life.pregnantUntil = -1;
      life.nextBirthAttempt = 0;
      life.pregnancyFather = none;
      clearGuardianOffer(life);
    }
  }
}
bool World::closeFamily(Id a, Id b) const {
  auto ancestors = [&](Id id) {
    std::set<Id> result;
    std::vector<Id> pending{id};
    while (!pending.empty()) {
      Id next = pending.back();
      pending.pop_back();
      if (next == none || !result.insert(next).second)
        continue;
      auto f = lives.find(next);
      if (f != lives.end()) {
        pending.push_back(f->second.mother);
        pending.push_back(f->second.father);
      }
    }
    return result;
  };
  auto aa = ancestors(a), bb = ancestors(b);
  for (Id id : aa)
    if (bb.contains(id))
      return true;
  return false;
}
void World::proposePartnership(Id actor, Id other) {
  const auto &a = lives.at(actor);
  auto &b = lives.at(other);
  if (actor == other || a.partner != none || b.partner != none || !meeting(*this, actor, other) ||
      trust(actor, other) < .3f || trust(other, actor) < .3f ||
      (b.proposedBy != none && b.proposedBy != actor && b.proposalUntil > time))
    throw std::runtime_error("family.error.partner");
  if (closeFamily(actor, other))
    throw std::runtime_error("family.error.related");
  b.proposedBy = actor;
  b.proposalUntil = time + day;
  log("family.proposed", actor, other);
  if (residents[other].automatic &&
      std::abs(residents[actor].aggression - residents[other].aggression) < .5f)
    acceptPartnership(other);
}
void World::acceptPartnership(Id actor) {
  auto &a = lives.at(actor);
  Id other = a.proposedBy;
  if (other == none || a.proposalUntil < time || a.partner != none ||
      lives.at(other).partner != none || !meeting(*this, actor, other) ||
      trust(actor, other) < .3f || trust(other, actor) < .3f || closeFamily(actor, other))
    throw std::runtime_error("family.error.proposal");
  a.partner = other;
  lives.at(other).partner = actor;
  a.proposedBy = lives.at(other).proposedBy = none;
  a.proposalUntil = lives.at(other).proposalUntil = 0;
  ++partnerships;
  log("family.partnered", actor, other);
}
void World::endPartnership(Id actor) {
  auto &life = lives.at(actor);
  Id other = life.partner;
  if (other == none)
    return;
  life.partner = none;
  if (lives.at(other).partner == actor)
    lives.at(other).partner = none;
  // A pregnancy records its father at conception, not from a later partnership.
  log("family.separated", actor, other);
}
void World::setFamilyPlanning(Id actor, bool willing) {
  if (!available(*this, actor))
    throw std::runtime_error("family.error.planning");
  lives.at(actor).wantsChildren = willing;
}
void World::familySocial(Id a, Id b) {
  if (!meeting(*this, a, b))
    return;
  for (Id actor : {a, b}) {
    auto &life = lives.at(actor);
    if (residents[actor].automatic && life.proposedBy == (actor == a ? b : a)) {
      try {
        acceptPartnership(actor);
      } catch (const std::runtime_error &) {
      }
      return;
    }
  }
  if (!residents[a].automatic || !residents[b].automatic || lives.at(a).partner != none ||
      lives.at(b).partner != none ||
      std::abs(residents[a].aggression - residents[b].aggression) >= .5f)
    return;
  auto key = (std::uint64_t(std::min(a, b)) << 32) | std::uint32_t(std::max(a, b));
  auto bond = relationships.find(key);
  if (bond == relationships.end() || bond->second.conversations < 3)
    return;
  try {
    proposePartnership(a, b);
  } catch (const std::runtime_error &) {
  }
}
void World::lifecycleUnavailable(Id actor) {
  auto it = lives.find(actor);
  if (it == lives.end())
    return;
  auto &life = it->second;
  endPartnership(actor);
  if (life.pregnantUntil >= 0)
    log("family.pregnancy_ended", actor);
  life.pregnantUntil = -1;
  life.nextBirthAttempt = 0;
  life.pregnancyFather = none;
  life.proposedBy = none;
  life.proposalUntil = 0;
  clearGuardianOffer(life);
  for (auto &[id, pending] : lives) {
    if (pending.proposedBy == actor) {
      pending.proposedBy = none;
      pending.proposalUntil = 0;
    }
    if (pending.guardianOfferedBy == actor || pending.guardianCandidate == actor)
      clearGuardianOffer(pending);
  }
}
Id World::deliverBirth(Id mother) {
  auto &life = lives.at(mother);
  if (!residents.at(mother).alive || !residents[mother].present || life.pregnantUntil < 0 ||
      life.pregnantUntil > time)
    throw std::runtime_error("family.error.state");
  if (residents.size() >= 500000)
    return none;
  const auto &parent = residents[mother];
  Vec3 origin = position(mother);
  int level = int(std::round(origin.y / 3));
  if (parent.ladder >= 0 || parent.vehicle != none || parent.lift != none ||
      parent.ambulance != none || parent.carriedBy != none || looseBodies.contains(mother) ||
      level < 0 || level >= config.floors || std::abs(origin.y - level * 3.f) > .05f ||
      !layout(level).supported(origin))
    return none;

  int floor = std::clamp(int(std::round(origin.y / 3)), 0, config.floors - 1);
  origin.y = floor * 3.f;
  Vec3 site = origin;
  bool placed = false;
  // Use a real supported clear location. A birth does not claim a stranger's bed.
  for (int ring = 1; ring <= 100 && !placed; ++ring)
    for (int step = 0; step < 16 && !placed; ++step) {
      float angle = step * 6.2831853f / 16;
      Vec3 candidate = origin + Vec3{std::cos(angle) * ring * .7f, 0, std::sin(angle) * ring * .7f};
      if (std::abs(candidate.y - origin.y) > .05f || !layout(floor).supported(candidate) ||
          !clearPosition(candidate))
        continue;
      bool clear = true;
      for (const auto &r : residents)
        if (r.alive && r.present && length(position(r.id) - candidate) < .6f) {
          clear = false;
          break;
        }
      if (clear) {
        site = candidate;
        placed = true;
      }
    }
  if (!placed)
    return none; // Retry when a supported delivery location becomes available.
  Resident child;
  child.id = Id(residents.size());
  child.account = account("Resident " + std::to_string(child.id + 1));
  child.name = "";
  child.age = 0;
  child.sex = random() < .5f ? 0 : 1;
  child.home = floor;
  child.pos = site;
  child.needsAt = time;
  child.hunger = child.thirst = child.bladder = .1f;
  child.energy = 1;
  child.strength = 2;
  child.aggression = .02f;
  child.personality = Personality::generated(config.seed, child.id);
  setAgeSleepSchedule(child);
  for (auto &interest : child.interests)
    interest = random();
  static const char *en[] = {"Alex", "Emma", "Leo", "Sophie", "Mei", "Jules", "Lin", "Chloe"};
  static const char *fr[] = {"Alexandre", "Emma", "Léo", "Sophie", "Mei", "Jules", "Lin", "Chloé"};
  static const char *zh[] = {"明", "雨桐", "俊杰", "思雅", "梅", "朱尔", "林", "若曦"};
  int choice = int(random() * 8);
  const auto &parentName = names.at(mother);
  auto surname = [](const std::string &s) {
    auto at = s.find_last_of(' ');
    return at == std::string::npos ? s : s.substr(at + 1);
  };
  std::string suffix = " · " + std::to_string(child.id + 1);
  LocalName name{std::string(en[choice]) + " " + surname(parentName.en) + suffix,
                 std::string(fr[choice]) + " " + surname(parentName.fr) + suffix,
                 std::string(zh[choice]) + " · " + parentName.zh + suffix};
  child.name = name.en;
  LifeState newborn;
  newborn.born = time;
  newborn.mother = mother;
  newborn.father = life.pregnancyFather;
  newborn.guardian = mother;
  life.pregnantUntil = -1;
  life.nextBirthAttempt = 0;
  life.pregnancyFather = none;
  life.nextConception = time + 180 * day;
  Id id = child.id;
  residents.push_back(child);
  names.push_back(std::move(name));
  residentHomes.push_back(none);
  lives.emplace(id, newborn);
  ++births;
  schedule(time + 60, EventKind::Decide, id);
  log("family.born", id, mother);
  return id;
}
void World::ensureLifecycleTick() {
  double at = time + 3600;
  for (const auto &[actor, life] : lives)
    if (const auto &r = residents.at(actor); r.alive && r.present) {
      if (life.pregnantUntil >= 0)
        at = std::min(at, std::max({time + .01, life.pregnantUntil, life.nextBirthAttempt}));
      if (r.age < 150) {
        double birthday = life.born + (r.age + 1) * year;
        if (birthday > time)
          at = std::min(at, birthday + .01);
      }
    }
  if (nextLifecycleAt >= time && nextLifecycleAt <= at)
    return;
  nextLifecycleAt = at;
  schedule(at, EventKind::LifecycleTick, 0);
}
void World::lifecycleTick() {
  std::vector<Id> due;
  std::set<Id> retirementAge;
  for (auto &[actor, life] : lives) {
    const auto &r = residents.at(actor);
    if (!r.alive || !r.present) {
      if (life.partner != none || life.pregnantUntil >= 0 || life.proposedBy != none)
        lifecycleUnavailable(actor);
      continue;
    }
    if (life.proposedBy != none && life.proposalUntil < time) {
      life.proposedBy = none;
      life.proposalUntil = 0;
    }
    if (life.guardianCandidate != none &&
        (life.guardianOfferUntil < time || guardianOf(actor) != life.guardianOfferedBy))
      clearGuardianOffer(life);
    if (life.pregnantUntil >= 0 && life.pregnantUntil <= time && life.nextBirthAttempt <= time)
      due.push_back(actor);
    int age = std::clamp(int(std::floor((time - life.born) / year)), 0, 150);
    if (r.age < 70 && age >= 70)
      retirementAge.insert(actor);
    if (r.age != age) {
      auto &person = residents[actor];
      int priorAge = person.age;
      person.age = age;
      if (age > priorAge && priorAge < 18)
        person.strength = std::max(person.strength, 2.f + 1.6f * std::min(18, age));
      if (person.automatic && ((priorAge < 6 && age >= 6) ||
                               (priorAge < 13 && age >= 13) ||
                               (priorAge < 18 && age >= 18)))
        setAgeSleepSchedule(person);
      if ((age >= 6 && !life.careBed) || age >= 18)
        endDependentVisit(actor);
      if (age >= 18) {
        life.guardian = none;
        clearGuardianOffer(life);
        life.careSponsor = none;
        Id group = householdOf(actor);
        if (group != none)
          households[group].dependents.erase(actor);
      }
      log("family.birthday", actor);
    }
  }
  // Never append while iterating residents or retaining a reference into that vector.
  for (Id mother : due)
    if (deliverBirth(mother) == none) {
      auto &life = lives.at(mother);
      if (life.nextBirthAttempt == 0)
        log("family.capacity", mother);
      life.nextBirthAttempt = time + 3600;
    }
  double today = std::floor(time / day);
  lastLifecycleDay = today;
  {
    for (auto &r : residents) {
      if (!r.alive || !r.present)
        continue;
      bool committed =
          r.age >= 70 && r.role != Role::Unemployed &&
          (r.carrying != none || r.bodyCarrying != none || r.medicalDuty != none ||
           r.escort != none || r.vehicle != none || r.lift != none || r.ambulance != none ||
           r.carriedBy != none || (r.task != TaskKind::None && r.task != TaskKind::Work) ||
           std::any_of(projects.begin(), projects.end(),
                       [&](const Project &p) {
                         return p.worker == r.id && p.state == ProjectState::Working;
                       }) ||
           std::any_of(repairs.begin(), repairs.end(),
                       [&](const Repair &p) { return p.worker == r.id && !p.complete; }) ||
           std::any_of(constructionTeams.begin(), constructionTeams.end(),
                       [&](const ConstructionTeam &t) {
                         return t.work != none && t.members.contains(r.id);
                       }));
      if (r.age >= 70 && (r.automatic || retirementAge.contains(r.id)) &&
          r.role != Role::Unemployed && !committed) {
        Id oldSite = r.jobSite;
        clockOut(r.id);
        if (oldSite != none)
          std::erase(facilities[oldSite].employees, r.id);
        if (r.task == TaskKind::Work)
          stopWalking(r.id);
        r.role = Role::Unemployed;
        r.jobSite = r.employer = none;
        log("family.retired", r.id);
      }
      auto &life = lives.at(r.id);
      Id partner = life.partner;
      if (r.sex != 0 || r.age < 20 || r.age > 42 || partner == none || life.pregnantUntil >= 0 ||
          !life.wantsChildren || !lives.at(partner).wantsChildren || life.nextConception > time ||
          r.health < 65 || r.hunger > .8f || r.thirst > .8f || !residents[partner].alive ||
          !residents[partner].present || residents[partner].leaving ||
          residents[partner].sex != 1 || residents[partner].age < 18 ||
          !meeting(*this, r.id, partner) || closeFamily(r.id, partner))
        continue;
      life.nextConception = time + day;
      if (random() < .0007f * config.fertility) {
        life.pregnantUntil = time + 280 * day;
        life.pregnancyFather = partner;
        log("family.pregnant", r.id, partner);
      }
    }
  }
  ensureLifecycleTick();
}
void World::validateLifecycle() const {
  if (lives.size() != residents.size() || !std::isfinite(nextLifecycleAt) || nextLifecycleAt < -1 ||
      !std::isfinite(lastLifecycleDay) || lastLifecycleDay < -1 ||
      lastLifecycleDay > std::floor(time / day) || births > 1000000000000ULL ||
      partnerships > 1000000000000ULL)
    throw std::runtime_error("family.error.state");
  auto valid = [&](Id id) { return id >= 0 && std::size_t(id) < residents.size(); };
  std::vector<int> childrenRemaining(residents.size(), 0);
  std::vector<std::vector<Id>> children(residents.size());
  for (const auto &[actor, life] : lives) {
    if (!valid(actor) || !std::isfinite(life.born) || life.born > time || life.born < -1e13 ||
        !std::isfinite(life.pregnantUntil) || life.pregnantUntil < -1 ||
        life.pregnantUntil > time + 280 * day + .1 || !std::isfinite(life.nextBirthAttempt) ||
        life.nextBirthAttempt < 0 || !std::isfinite(life.nextConception) ||
        life.nextConception < 0 || !std::isfinite(life.proposalUntil) || life.proposalUntil < 0)
      throw std::runtime_error("family.error.state");
    for (Id ref : {life.partner, life.mother, life.father, life.pregnancyFather, life.proposedBy,
                    life.guardian, life.guardianOfferedBy, life.guardianCandidate, life.careSponsor,
                    life.careEscort})
      if (ref != none && (!valid(ref) || ref == actor))
        throw std::runtime_error("family.error.state");
    if (!std::isfinite(life.guardianOfferUntil) || life.guardianOfferUntil < 0 ||
        life.guardianOfferUntil > time + day + .01 ||
        ((life.guardianCandidate == none) != (life.guardianOfferedBy == none)) ||
        ((life.guardianCandidate == none) != (life.guardianOfferUntil == 0)) ||
        (life.guardianCandidate != none && life.guardianCandidate == life.guardianOfferedBy) ||
        (life.guardian != none && residents[life.guardian].age < 18))
      throw std::runtime_error("family.error.state");
    const bool visiting = life.careEscort != none;
    if (!std::isfinite(life.careRetryAt) || life.careRetryAt < 0 ||
        life.careRetryAt > time + 3600 || !std::isfinite(life.careUntil) ||
        life.careUntil < 0 || life.careUntil > time + 6 * 3600 ||
        (life.careSponsor != none && residents[life.careSponsor].age < 18) ||
        (visiting != (life.careUntil > 0)) ||
        (visiting ? (life.careDestination < 0 || residents[life.careEscort].age < 18 ||
                     std::size_t(life.careDestination) >=
                         (life.careBed ? housing.size() : facilities.size()))
                  : (life.careDestination != none || life.careBed || life.careStarted)))
      throw std::runtime_error("family.error.state");
    if ((life.partner != none && lives.at(life.partner).partner != actor) ||
        (life.mother != none && life.mother == life.father) ||
        (life.pregnantUntil < 0 && life.pregnancyFather != none) ||
        (life.pregnantUntil >= 0 &&
         (residents[actor].sex != 0 || residents[actor].age < 18 ||
          (life.pregnancyFather != none && residents[life.pregnancyFather].sex != 1))))
      throw std::runtime_error("family.error.state");
    for (Id parent : {life.mother, life.father})
      if (parent != none) {
        ++childrenRemaining[actor];
        children[parent].push_back(actor);
      }
  }
  std::deque<Id> ready;
  for (Id id = 0; id < Id(residents.size()); ++id)
    if (childrenRemaining[id] == 0)
      ready.push_back(id);
  std::size_t seen = 0;
  while (!ready.empty()) {
    Id id = ready.front();
    ready.pop_front();
    ++seen;
    for (Id child : children[id])
      if (--childrenRemaining[child] == 0)
        ready.push_back(child);
  }
  if (seen != residents.size())
    throw std::runtime_error("family.error.state");
}
} // namespace mega
