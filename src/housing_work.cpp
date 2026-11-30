#include "mega/world.hpp"
#include <algorithm>
namespace mega {
Vec3 World::homePosition(Id id) const {
  const auto &h = housing.at(id);
  return h.custom ? h.location : layout(h.floor).bed(h.floor, h.bed);
}
namespace {
HousingWork contract(const World &w, Id actor, int floor) {
  const auto &r = w.residents.at(actor);
  if (!r.alive || !r.present || floor < 0 || floor >= w.config.floors)
    throw std::runtime_error("structure.error.floor");
  Id workshop = w.nearestAt({0, floor * 3.f, 0}, FacilityKind::Workshop);
  if (workshop == none)
    throw std::runtime_error("structure.error.workshop");
  HousingWork p;
  p.id = Id(w.housingWorks.size());
  p.actor = actor;
  p.payer = actor == w.dormOwner ? w.dormAccount : r.account;
  p.workshop = workshop;
  p.contractor = w.facilities[workshop].owner;
  p.floor = floor;
  return p;
}
ConstructionQuote housingQuote(const HousingWork &p) {
  return {p.payer, p.workshop, p.budget, 0, HousingWork::materialUnits, p.total, p.site, p.width,
          p.depth};
}
HousingWork planBed(const World &w, Id actor, int floor, Vec3 pos) {
  auto p = contract(w, actor, floor);
  if (!w.floorPlans[floor].deck || w.structuralFloorLocked(floor))
    throw std::runtime_error("structure.error.floor");
  pos.y = floor * 3.f;
  if (!std::isfinite(pos.x) || !std::isfinite(pos.z))
    throw std::runtime_error("structure.error.plot");
  w.checkBedPlacement(floor, pos);
  p.site = pos;
  return p;
}
HousingWork planNewFloor(const World &w, Id actor, int width, int depth) {
  if (actor != w.dormOwner && w.config.mode != Mode::Cheat)
    throw std::runtime_error("structure.error.permission");
  if (w.config.layoutVersion < 2 || w.config.floors >= 10000 || width < 96 || depth < 72 ||
      width > 2048 || depth > 2048)
    throw std::runtime_error("build.error.dimensions");
  for (const auto &p : w.housingWorks)
    if (p.kind == HousingWorkKind::AddFloor && p.state != ProjectState::Completed)
      throw std::runtime_error("structure.error.busy");
  if (!w.floorPlans.back().deck || w.structuralFloorLocked(w.config.floors - 1))
    throw std::runtime_error("structure.error.floor");
  auto p = contract(w, actor, w.config.floors - 1);
  p.kind = HousingWorkKind::AddFloor;
  p.width = width;
  p.depth = depth;
  p.budget = Money(width) * depth * 3500;
  p.site = w.layout(p.floor).landing(0, p.floor * 3.f);
  p.remaining = p.total = std::max(7200.0, double(width) * depth * 1.8);
  w.checkInteriorEgress(p.floor, p.site);
  return p;
}
} // namespace
ConstructionQuote World::surveyBed(Id actor, int floor, Vec3 pos) const {
  return housingQuote(planBed(*this, actor, floor, pos));
}
Id World::commissionBed(Id actor, int floor, Vec3 pos, const ConstructionQuote *expected) {
  auto p = planBed(*this, actor, floor, pos);
  checkConstructionFunding(housingQuote(p), expected);
  HousingUnit h;
  h.owner = p.payer;
  h.floor = floor;
  h.bed = 1000000 + Id(housing.size());
  h.custom = true;
  h.location = p.site;
  h.active = false;
  h.price = housingPrice(floor);
  h.rent = h.price / 100;
  p.home = Id(housing.size());
  p.escrow = account("Bed construction escrow");
  pay(p.payer, p.escrow, p.budget, "bed-construction");
  floorHomes[floor].push_back(p.home);
  housing.push_back(h);
  housingWorks.push_back(p);
  log("housing.construction", actor, p.id);
  return p.id;
}
Id World::proposeHomeRemoval(Id actor, Id home, Money compensation) {
  const auto &h = housing.at(home);
  auto p = contract(*this, actor, h.floor);
  if (!h.active || compensation < 0 || compensation > 1000000000 ||
      (h.owner != residents[actor].account && actor != dormOwner))
    throw std::runtime_error("Only the owner or dormitory manager may propose removal");
  for (auto &old : housingWorks)
    if (old.home == home && old.state != ProjectState::Completed)
      throw std::runtime_error("This bed already has a construction contract");
  p.kind = HousingWorkKind::RemoveBed;
  p.home = home;
  p.site = homePosition(home);
  p.budget = 80000;
  p.offer = compensation;
  p.ownerOffer = std::clamp(h.price, Money(0), Money(1000000000));
  p.offeredOwner = h.owner;
  p.offeredTenant = h.tenant;
  p.remaining = p.total = 3600;
  p.supplied = true;
  p.state = ProjectState::AwaitingConsent;
  housingWorks.push_back(p);
  reviseHomeRemoval(actor, p.id, compensation, p.ownerOffer);
  return p.id;
}
void World::consentHomeRemoval(Id resident, Id id) {
  replyHomeRemoval(resident, id, true);
}
bool World::homeRemovalNoticeCurrent(Id id) const {
  const auto &p = housingWorks.at(id);
  if (p.kind != HousingWorkKind::RemoveBed)
    return false;
  const auto &h = housing.at(p.home);
  if (p.offeredOwner != none && (p.offeredOwner != h.owner || p.offeredTenant != h.tenant))
    return false;
  if (p.replacementOwner == none || p.replacement == none)
    return true;
  const auto &next = housing.at(p.replacement);
  return next.active && next.tenant == none && next.owner == p.replacementOwner &&
         next.rent == p.replacementRent;
}
namespace {
bool atDisputedHome(const World &w, const HousingWork &p, Id tenant) {
  if (tenant == none || tenant == p.actor)
    return false;
  const auto &actor = w.residents[p.actor];
  const auto &renter = w.residents[tenant];
  if (!actor.alive || !actor.present || actor.age < 18 || actor.surrendered ||
      actor.activity == Activity::Sleeping || !renter.alive || !renter.present ||
      renter.activity == Activity::Sleeping || w.inCustody(p.actor) || w.inCustody(tenant) ||
      actor.lift != none || actor.vehicle != none || actor.ambulance != none ||
      renter.lift != none || renter.vehicle != none || renter.ambulance != none ||
      actor.carriedBy != none || renter.carriedBy != none ||
      w.looseBodies.contains(p.actor) || w.looseBodies.contains(tenant) ||
      w.climbing(p.actor) || w.climbing(tenant) ||
      (actor.opponent != none && actor.opponent != tenant) ||
      (renter.opponent != none && renter.opponent != p.actor) ||
      std::abs(w.position(p.actor).y - p.site.y) > .45f ||
      std::abs(w.position(tenant).y - p.site.y) > .45f ||
      !w.near(p.actor, p.site, 4) || !w.near(tenant, p.site, 4) ||
      !w.near(p.actor, w.position(tenant), 2.5f))
    return false;
  Vec3 eye{0, 1.4f, 0};
  return w.lineOfSight(w.position(p.actor) + eye, w.position(tenant) + eye);
}
} // namespace
void World::beginHomeEviction(Id actor, Id id) {
  auto &p = housingWorks.at(id);
  if (p.actor != actor || p.state != ProjectState::AwaitingConsent ||
      !homeRemovalNoticeCurrent(id))
    throw std::runtime_error("structure.error.permission");
  const auto &home = housing[p.home];
  Id tenant = home.tenant;
  if ((actor != dormOwner && home.owner != residents[actor].account) ||
      !p.refused.contains(tenant) || !atDisputedHome(*this, p, tenant))
    throw std::runtime_error("housing.eviction_meet");
  Id incident = none;
  if (p.evictionIncident != none) {
    const auto &prior = incidents[p.evictionIncident];
    if (!prior.resolved && prior.offender == actor && prior.victim == tenant)
      incident = prior.id;
  }
  if (incident == none) {
    incident = recordCrime(CrimeKind::ForcedEviction, actor, tenant, true);
    incidents[incident].evictionWork = id;
    p.evictionIncident = incident;
    p.evictionYieldUntil = -1;
    rememberEncounter(actor, tenant, EncounterKind::Eviction, 0, -.4f);
    residents[tenant].happiness = std::max(0.f, residents[tenant].happiness - .12f);
    for (const auto &statement : incidents[incident].witnesses)
      if (statement.witness != tenant && statement.identifies)
        rememberEncounter(actor, statement.witness, EncounterKind::Eviction, 0, -.18f);
    log("housing.eviction_started", actor, tenant);
  } else if (p.evictionYieldUntil > time) {
    throw std::runtime_error("housing.eviction_pending");
  }
  if (tenant != player && residents[tenant].automatic &&
      chooseSocial(tenant, actor, ChoiceKind::Surrender, incident).willing)
    yieldHomeEviction(tenant, id);
}
void World::yieldHomeEviction(Id tenant, Id id) {
  auto &p = housingWorks.at(id);
  if (p.state != ProjectState::AwaitingConsent || !homeRemovalNoticeCurrent(id) ||
      p.evictionIncident == none || !p.refused.contains(tenant) ||
      housing[p.home].tenant != tenant || !atDisputedHome(*this, p, tenant))
    throw std::runtime_error("housing.eviction_meet");
  const auto &incident = incidents[p.evictionIncident];
  if (incident.resolved || incident.offender != p.actor || incident.victim != tenant ||
      p.evictionYieldUntil > time)
    throw std::runtime_error("housing.eviction_meet");
  surrender(tenant);
  p.evictionYieldUntil = residents[tenant].surrenderUntil;
  log("housing.eviction_yielded", tenant, p.actor);
}
bool World::homeEvictionReady(Id id) const {
  const auto &p = housingWorks.at(id);
  if (p.state != ProjectState::AwaitingConsent || p.evictionIncident == none ||
      p.evictionYieldUntil <= time || !homeRemovalNoticeCurrent(id))
    return false;
  const auto &incident = incidents[p.evictionIncident];
  Id tenant = housing[p.home].tenant;
  if (incident.resolved || incident.offender != p.actor || incident.victim != tenant ||
      !p.refused.contains(tenant) || !atDisputedHome(*this, p, tenant))
    return false;
  const auto &renter = residents[tenant];
  return renter.surrendered && renter.activity == Activity::Surrendered &&
         renter.surrenderUntil == p.evictionYieldUntil;
}
Id World::homeEvictionConflict(Id actor, Id victim) const {
  if (actor == none || victim == none || actor == victim)
    return none;
  for (const auto &p : housingWorks) {
    if (p.evictionIncident == none || p.cancelled || p.state == ProjectState::Completed)
      continue;
    const auto &incident = incidents[p.evictionIncident];
    auto involved = [&](Id who) {
      return who == incident.offender || who == incident.victim || who == incident.warden;
    };
    if (involved(actor) && involved(victim) &&
        (near(actor, p.site, 5) || near(victim, p.site, 5)))
      return p.id;
  }
  return none;
}
void World::recordEvictionHarm(Id actor, Id victim, float injury, bool fatal) {
  Id id = homeEvictionConflict(actor, victim);
  if (id == none || (!fatal && injury <= 0))
    return;
  auto &harm = housingWorks[id].evictionHarm;
  auto prior = std::find_if(harm.begin(), harm.end(), [&](const EvictionHarm &entry) {
    return entry.actor == actor && entry.victim == victim;
  });
  if (prior == harm.end()) {
    harm.push_back({actor, victim, time, injury, fatal});
  } else {
    prior->at = time;
    prior->injury += injury;
    prior->fatal = prior->fatal || fatal;
  }
}
void World::fundHomeRemoval(Id actor, Id id, bool force) {
  auto &p = housingWorks.at(id);
  if (p.kind != HousingWorkKind::RemoveBed)
    throw std::runtime_error("structure.error.permission");
  auto &h = housing.at(p.home);
  if (actor != p.actor || p.state != ProjectState::AwaitingConsent || !h.active ||
      !residents.at(actor).alive || !residents[actor].present)
    throw std::runtime_error("Invalid housing removal contract");
  if (!homeRemovalNoticeCurrent(id) || structuralFloorLocked(h.floor))
    throw std::runtime_error("structure.error.changed");
  if (h.owner != residents[actor].account && actor != dormOwner)
    throw std::runtime_error("structure.error.permission");
  for (const auto &r : residents)
    if (r.account == h.owner && r.alive && r.present && !p.consented.contains(r.id))
      throw std::runtime_error("Property owner has not accepted the buyout");
  Id tenant = h.tenant, replacement = none;
  if (force && !homeEvictionReady(id))
    throw std::runtime_error("housing.eviction_requires_yield");
  if (tenant != none && residents[tenant].alive && residents[tenant].present) {
    if (!p.consented.contains(tenant) && !force)
      throw std::runtime_error("housing.eviction_requires_consent");
    auto reachable = [&](Id bed) {
      const auto &next = housing.at(bed);
      Vec3 destination = homePosition(bed);
      if (bed == p.home || !next.active || next.tenant != none ||
          structuralFloorLocked(next.floor) || homeStructuralHold(bed) ||
          !layout(next.floor).supported(destination) ||
          dangerAt(destination) > .02f ||
          std::any_of(housingWorks.begin(), housingWorks.end(), [&](const HousingWork &work) {
            return work.home == bed && work.state != ProjectState::Completed;
          }))
        return false;
      try {
        const auto &r = residents[tenant];
        Vec3 from = r.lift != none || r.ambulance != none || r.vehicle != none || climbing(tenant)
                        ? p.site
                        : position(tenant);
        auto route = walkingRoute(tenant, from, destination);
        return length(route.back().p - destination) < 2;
      } catch (const std::runtime_error &) {
        return false;
      }
    };
    if (p.replacement != none) {
      if (reachable(p.replacement))
        replacement = p.replacement;
    } else {
      std::vector<std::pair<float, Id>> candidates;
      for (Id bed = 0; bed < Id(housing.size()); ++bed)
        if (bed != p.home && housing[bed].active && housing[bed].tenant == none)
          candidates.emplace_back(length(homePosition(bed) - p.site), bed);
      std::sort(candidates.begin(), candidates.end());
      auto chosen = std::find_if(candidates.begin(), candidates.end(),
                                 [&](const auto &bed) { return reachable(bed.second); });
      if (chosen != candidates.end())
        replacement = chosen->second;
    }
    if (replacement == none)
      throw std::runtime_error("housing.no_reachable_replacement");
  }
  if (tenant != none && p.offer < h.arrears)
    throw std::runtime_error("structure.error.arrears");
  Money buyout = h.owner == p.payer ? 0 : (p.ownerOffer < 0 ? h.price : p.ownerOffer);
  Money total = p.budget + buyout + (tenant == none ? 0 : p.offer) +
                (replacement == none ? 0 : housing[replacement].rent);
  if (accounts[p.payer].balance < total)
    throw std::runtime_error("Insufficient compensation and construction budget");
  p.escrow = account("Housing removal escrow");
  pay(p.payer, p.escrow, total, "relocation-funding");
  pay(p.escrow, h.owner, buyout, "property-buyout");
  if (tenant != none) {
    Money debt = std::min(h.arrears, p.offer);
    pay(p.escrow, h.owner, debt, "relocation-rent-arrears");
    pay(p.escrow, residents[tenant].account, p.offer - debt, "tenant-relocation-compensation");
  }
  if (replacement != none) {
    auto &next = housing[replacement];
    pay(p.escrow, next.owner, next.rent, "replacement-bed-rent");
    next.tenant = tenant;
    next.paidUntil = time + 86400;
    next.arrears = 0;
    residentHomes[tenant] = replacement;
    residents[tenant].home = next.floor;
  } else if (tenant != none)
    residentHomes[tenant] = none;
  if (force) {
    auto &renter = residents[tenant];
    renter.happiness = std::max(0.f, renter.happiness - .3f);
    renter.surrendered = false;
    renter.surrenderUntil = 0;
    renter.activity = Activity::Idle;
  } else if (replacement != none) {
    auto &renter = residents[tenant];
    renter.happiness = std::max(0.f, renter.happiness - .05f);
  }
  h.owner = p.payer;
  h.tenant = none;
  h.arrears = 0;
  h.paidUntil = 0;
  h.listed = false;
  p.replacement = replacement;
  p.replacementOwner = replacement == none ? none : housing[replacement].owner;
  p.replacementRent = replacement == none ? -1 : housing[replacement].rent;
  p.offeredTenant = tenant;
  p.forced = force;
  p.state = ProjectState::Funded;
  if (homeRelocationPending(id)) {
    try {
      resumeHomeRelocation(tenant, id);
    } catch (const std::runtime_error &) {
      // The paid address is available for a retry after the interruption.
    }
  }
}

bool World::homeRelocationPending(Id id) const {
  const auto &p = housingWorks.at(id);
  if (p.kind != HousingWorkKind::RemoveBed || p.escrow == none || p.relocationArrived ||
      p.offeredTenant == none || p.replacement == none)
    return false;
  const auto &tenant = residents[p.offeredTenant];
  return tenant.alive && tenant.present && residentHomes[tenant.id] == p.replacement &&
         housing[p.replacement].active && housing[p.replacement].tenant == tenant.id;
}
void World::resumeHomeRelocation(Id resident, Id id) {
  const auto &p = housingWorks.at(id);
  if (!homeRelocationPending(id) || p.offeredTenant != resident)
    throw std::runtime_error("structure.error.permission");
  travel(resident, homePosition(p.replacement), TaskKind::Home, resident);
}
bool World::homeRemovalWaitingForTenant(Id id) const {
  const auto &p = housingWorks.at(id);
  if (p.kind != HousingWorkKind::RemoveBed)
    return false;
  if (p.offeredTenant != none && residents[p.offeredTenant].alive &&
      residents[p.offeredTenant].present && near(p.offeredTenant, p.site, 1.3f))
    return true;
  if (p.evictionIncident == none)
    return false;
  return std::any_of(remains.begin(), remains.end(), [&](const Remains &body) {
    if (body.cremated || body.lost || body.storage != none || body.ambulance != none ||
        body.lift != none)
      return false;
    Vec3 at = body.carrier == none ? body.pos : position(body.carrier);
    return length(at - p.site) < 1.5f;
  });
}
const char *World::homeRemovalHold(Id id) const {
  const auto &p = housingWorks.at(id);
  if (p.kind != HousingWorkKind::RemoveBed)
    return nullptr;
  if (homeRemovalWaitingForTenant(id))
    return "housing.waiting_for_clearance";
  try {
    checkPlotContents(bedPlot(p.site), p.material);
  } catch (const std::runtime_error &) {
    return "structure.error.contents";
  }
  return nullptr;
}

void World::replyHomeRemoval(Id resident, Id id, bool accept) {
  auto &p = housingWorks.at(id);
  if (p.kind != HousingWorkKind::RemoveBed || p.state != ProjectState::AwaitingConsent)
    throw std::runtime_error("structure.error.permission");
  const auto &h = housing.at(p.home);
  const auto &r = residents.at(resident);
  if (!r.alive || !r.present || (h.tenant != resident && h.owner != r.account))
    throw std::runtime_error("structure.error.permission");
  if (!homeRemovalNoticeCurrent(id))
    throw std::runtime_error("build.notice_changed");
  if (accept) {
    p.consented.insert(resident);
    p.refused.erase(resident);
  } else {
    p.consented.erase(resident);
    p.refused.insert(resident);
  }
  if (resident == h.tenant)
    p.evictionYieldUntil = -1;
}
void World::counterHomeRemoval(Id resident, Id id, Money demand) {
  if (demand < 0 || demand > 1000000000)
    throw std::runtime_error("structure.error.offer");
  replyHomeRemoval(resident, id, false);
  housingWorks[id].demands[resident] = demand;
}
void World::counterHomeRemovalMovingCosts(Id resident, Id id, Money demand) {
  const auto &p = housingWorks.at(id);
  if (p.kind != HousingWorkKind::RemoveBed || housing.at(p.home).tenant != resident ||
      demand < 0 || demand > 1000000000)
    throw std::runtime_error("structure.error.offer");
  replyHomeRemoval(resident, id, false);
  housingWorks[id].movingDemand = demand;
}
void World::reviseHomeRemoval(Id actor, Id id, Money tenantOffer, Money ownerOffer,
                              Id replacement) {
  auto &p = housingWorks.at(id);
  if (p.kind != HousingWorkKind::RemoveBed || p.state != ProjectState::AwaitingConsent)
    throw std::runtime_error("structure.error.permission");
  auto &h = housing.at(p.home);
  if (actor != p.actor || !residents.at(actor).alive || !residents[actor].present ||
      (h.owner != residents[actor].account && actor != dormOwner) ||
      tenantOffer < 0 || tenantOffer > 1000000000 || ownerOffer < 0 || ownerOffer > 1000000000 ||
      (replacement != none && (replacement < 0 || std::size_t(replacement) >= housing.size() ||
                               !housing[replacement].active ||
                               housing[replacement].tenant != none || replacement == p.home)))
    throw std::runtime_error("structure.error.offer");
  if (p.offeredOwner != h.owner || p.offeredTenant != h.tenant) {
    p.demands.clear();
    p.movingDemand = -1;
  }
  p.offer = tenantOffer;
  p.ownerOffer = ownerOffer;
  p.offeredOwner = h.owner;
  p.offeredTenant = h.tenant;
  p.replacement = replacement;
  p.replacementOwner = replacement == none ? none : housing[replacement].owner;
  p.replacementRent = replacement == none ? -1 : housing[replacement].rent;
  p.evictionYieldUntil = -1;
  p.consented.clear();
  p.refused.clear();
  for (const auto &r : residents) {
    if (!r.alive || !r.present || (r.id != h.tenant && r.account != h.owner))
      continue;
    Money tenantDemand = std::max(h.rent * 7 + 10000 + Money(r.aggression * 20000), p.movingDemand);
    Money ownerDemand = h.price;
    if (p.demands.contains(r.id)) {
      if (r.account == h.owner)
        ownerDemand = std::max(ownerDemand, p.demands[r.id]);
      else
        tenantDemand = std::max(tenantDemand, p.demands[r.id]);
    }
    bool enough = (r.id != h.tenant || p.offer >= tenantDemand) &&
                  (r.account != h.owner || p.ownerOffer >= ownerDemand);
    if (r.id == actor || (r.automatic && r.id != player && enough))
      p.consented.insert(r.id);
    else if (r.id != player && r.automatic) {
      p.refused.insert(r.id);
      p.demands[r.id] = std::min(r.account == h.owner ? ownerDemand : tenantDemand, Money(1000000000));
      if (r.id == h.tenant)
        p.movingDemand = std::min(tenantDemand, Money(1000000000));
    }
  }
}
void World::cancelHomeRemoval(Id actor, Id id) {
  auto &p = housingWorks.at(id);
  if (actor != p.actor || p.kind != HousingWorkKind::RemoveBed ||
      p.state != ProjectState::AwaitingConsent || !residents.at(actor).alive ||
      !residents[actor].present)
    throw std::runtime_error("structure.error.permission");
  p.cancelled = true;
  p.state = ProjectState::Completed;
}
ConstructionQuote World::surveyNewFloor(Id actor, int width, int depth) const {
  return housingQuote(planNewFloor(*this, actor, width, depth));
}
Id World::commissionFloor(Id actor, int width, int depth, const ConstructionQuote *expected) {
  auto p = planNewFloor(*this, actor, width, depth);
  checkConstructionFunding(housingQuote(p), expected);
  p.escrow = account("New floor escrow");
  pay(p.payer, p.escrow, p.budget, "new-floor-construction");
  housingWorks.push_back(p);
  return p.id;
}
Vec3 World::housingWorkDestination(Id id) const {
  const auto &p = housingWorks.at(id);
  if (!p.supplied) {
    if (p.material == none)
      return facilities[p.workshop].pos + Vec3{0, 0, 1.6f};
    if (items[p.material].carrier != p.worker)
      return items[p.material].pos;
  }
  return accessible(p.site + Vec3{1.5f, 0, 0});
}
void World::assignHousingWork(Id worker, Id id) {
  auto &p = housingWorks.at(id);
  auto &r = residents.at(worker);
  if (p.material != none && !usableConstructionMaterials(p.material))
    throw std::runtime_error("structure.error.replacement_materials");
  if (!r.alive || !r.present || r.role != Role::Builder || builderCommitted(worker) ||
      r.carrying != none || p.worker != none || p.state != ProjectState::Funded)
    throw std::runtime_error("Builder cannot accept this housing contract");
  for (auto &other : housingWorks)
    if (other.worker == worker && other.state == ProjectState::Working)
      throw std::runtime_error("Builder already has a housing contract");
  travel(worker, housingWorkDestination(id), TaskKind::None, none);
  p.worker = worker;
  p.state = ProjectState::Working;
}
void World::beginHousingWork(Id worker, Id id) {
  const auto &p = housingWorks.at(id);
  auto &r = residents.at(worker);
  if (p.material != none && !usableConstructionMaterials(p.material))
    throw std::runtime_error("structure.error.replacement_materials");
  if (p.state != ProjectState::Working || p.worker != worker ||
      !canAttendConstruction(worker, Role::Builder) || !near(worker, housingWorkDestination(id), 2))
    throw std::runtime_error("structure.error.attend");
  r.activity = Activity::Working;
}
void World::housingWorkTick() {
  for (const auto &p : housingWorks) {
    if (!homeRelocationPending(p.id))
      continue;
    const auto &tenant = residents[p.offeredTenant];
    if (tenant.automatic && tenant.activity == Activity::Idle && tenant.route.empty()) {
      try {
        resumeHomeRelocation(tenant.id, p.id);
      } catch (const std::runtime_error &) {
        // Custody or a blocked path may clear on a later tick.
      }
    }
  }
  for (auto &p : housingWorks)
    if (p.state == ProjectState::Working && p.worker != none) {
      auto &r = residents[p.worker];
      if (!r.alive || !r.present || r.role != Role::Builder) {
        p.worker = none;
        p.state = ProjectState::Funded;
        p.workedAt = -1;
        continue;
      }
      if (p.material != none && !usableConstructionMaterials(p.material)) {
        p.workedAt = -1;
        p.blocked = "structure.error.replacement_materials";
        continue;
      }
      if (!canAttendConstruction(r.id, Role::Builder)) {
        p.workedAt = -1;
        continue;
      }
      if (const char *hold = homeRemovalHold(p.id)) {
        p.workedAt = -1;
        p.blocked = hold;
        continue;
      }
      if (p.kind == HousingWorkKind::RemoveBed)
        p.blocked.clear();
      if (!p.supplied) {
        if (p.material == none) {
          if (!near(r.id, facilities[p.workshop].pos))
            continue;
          p.material = buyConstructionMaterials(r.id, p.workshop, p.payer, p.escrow, p.workshop,
                                                 HousingWork::materialUnits,
                                                 Money(HousingWork::materialUnits) * 20000,
                                                "housing-building-materials");
          if (p.material == none)
            continue;
          travel(r.id, housingWorkDestination(p.id), TaskKind::None, none);
          continue;
        }
        if (items[p.material].carrier != r.id) {
          if (!recoverConstructionMaterials(r.id, p.material))
            continue;
          travel(r.id, housingWorkDestination(p.id), TaskKind::None, none);
          continue;
        }
        if (!near(r.id, p.site, 2) || !unloadConstructionMaterials(r.id, p.material, p.site))
          continue;
        p.supplied = true;
      }
      if (r.activity != Activity::Working || !near(r.id, p.site, 2)) {
        p.workedAt = -1;
        continue;
      }
      if (p.workedAt < 0) {
        p.workedAt = time;
        continue;
      }
      double dt = std::min({60.0, p.remaining, std::max(0.0, time - p.workedAt)});
      p.workedAt = time;
      Money wage = Money(std::ceil(dt / 3600 * r.hourlyWage));
      if (accounts[p.escrow].balance < wage)
        continue;
      pay(p.escrow, r.account, wage, "housing-construction-wage");
      p.remaining = std::max(0.0, p.remaining - dt);
      if (p.remaining == 0) {
        if (p.kind == HousingWorkKind::RemoveBed) {
          bool occupied = false;
          for (const auto &other : residents)
            if (other.id != r.id && other.alive && other.present && near(other.id, p.site, 1.3f)) {
              occupied = true;
              break;
            }
          if (occupied) {
            p.remaining = 60;
            continue;
          }
          housing[p.home].active = false;
        } else if (p.kind == HousingWorkKind::BuildBed) {
          try {
            checkBedPlacement(p.floor, p.site, p.id);
          } catch (const std::runtime_error &error) {
            p.blocked = error.what();
            continue;
          }
          housing[p.home].active = true;
        } else {
          floorPlans.push_back({p.width, p.depth});
          ++config.floors;
          invalidateGeometry(p.floor);
        }
        p.blocked.clear();
        p.state = ProjectState::Completed;
        r.activity = Activity::Idle;
        if (p.material != none) {
          items[p.material].consumed = true;
          items[p.material].reservedAt = none;
        }
        pay(p.escrow, p.contractor, accounts[p.escrow].balance, "housing-contractor-profit");
        invalidateGeometry(p.floor);
        if (p.kind == HousingWorkKind::BuildBed)
          replanGeometryRoutes(p.floor, {{p.site + Vec3{-.59f, 0, -1.25f},
                                         p.site + Vec3{.59f, 1.1f, 1.25f}}});
        repriceHousing();
        log("housing.work_completed", r.id, p.id);
      }
    }
}
} // namespace mega
