#include "mega/world.hpp"
#include <algorithm>
namespace mega {
Id World::buyConstructionMaterials(Id worker, Id workshop, Id payer, Id escrow, Id reservation,
                                    int units, Money cost, const char *reason) {
  auto &r = residents[worker];
  auto &source = facilities[workshop];
  if (!r.alive || !r.present || r.carrying != none || !onShift(worker) || inCustody(worker) ||
      !operational(workshop) || source.stock < units || accounts[escrow].balance < cost)
    return none;
  Item shipment;
  shipment.id = Id(items.size());
  shipment.kind = ItemKind::Materials;
  shipment.owner = payer;
  shipment.carrier = worker;
  shipment.pos = position(worker);
  shipment.reservedAt = reservation;
  pay(escrow, operatingAccount(workshop), cost, reason);
  source.stock -= units;
  items.push_back(shipment);
  r.carrying = shipment.id;
  return shipment.id;
}
bool World::recoverConstructionMaterials(Id worker, Id material) {
  if (!usableConstructionMaterials(material))
    return false;
  auto &r = residents[worker];
  auto &shipment = items[material];
  if (!r.alive || !r.present || inCustody(worker) ||
      shipment.carrier != none || r.carrying != none || airborneItems.contains(material) ||
      !near(worker, shipment.pos))
    return false;
  shipment.carrier = worker;
  r.carrying = material;
  return true;
}
bool World::unloadConstructionMaterials(Id worker, Id material, Vec3 site) {
  if (!usableConstructionMaterials(material))
    return false;
  auto &r = residents[worker];
  auto &shipment = items[material];
  if (shipment.carrier != worker || r.carrying != material)
    return false;
  shipment.pos = site;
  shipment.carrier = none;
  r.carrying = none;
  return true;
}
bool World::usableConstructionMaterials(Id material) const {
  if (material < 0 || std::size_t(material) >= items.size())
    return false;
  const auto &shipment = items[material];
  return shipment.kind == ItemKind::Materials && !shipment.consumed && shipment.durability > .2f;
}
bool World::canAttendConstruction(Id worker, Role role) const {
  const auto &r = residents.at(worker);
  return r.alive && r.present && r.role == role && onShift(worker) && !inCustody(worker) &&
         r.lift == none && r.vehicle == none && r.ambulance == none && r.carriedBy == none &&
         !looseBodies.contains(worker) && !climbing(worker);
}
void World::retireConstructionMaterials(Id material, bool discard) {
  if (material < 0 || std::size_t(material) >= items.size())
    return;
  auto &shipment = items[material];
  if (shipment.carrier != none) {
    auto &carrier = residents[shipment.carrier];
    shipment.pos = position(carrier.id);
    if (carrier.carrying == material)
      carrier.carrying = none;
  }
  shipment.carrier = shipment.reservedAt = none;
  shipment.consumed = shipment.consumed || discard;
}
std::optional<ConstructionRecovery> World::constructionRecovery(CrewContractKind kind,
                                                                 Id work) const {
  ConstructionRecovery recovery;
  switch (kind) {
  case CrewContractKind::Facility: {
    const auto &p = projects.at(work);
    if ((p.state != ProjectState::Funded && p.state != ProjectState::Working) ||
        !p.requiresMaterials())
      return {};
    recovery = {projectPayer(work), p.escrow, p.materialItem, Money(p.materials) * 20000};
    break;
  }
  case CrewContractKind::Housing: {
    const auto &p = housingWorks.at(work);
    if (p.state != ProjectState::Funded && p.state != ProjectState::Working)
      return {};
    recovery = {p.payer, p.escrow, p.material, Money(HousingWork::materialUnits) * 20000};
    break;
  }
  case CrewContractKind::Expansion: {
    const auto &p = expansions.at(work);
    if (p.complete)
      return {};
    recovery = {p.owner, p.escrow, p.material, Money(p.materials) * 20000};
    break;
  }
  case CrewContractKind::Repair: {
    const auto &p = repairs.at(work);
    if (p.complete)
      return {};
    recovery = {p.payer == none ? operatingAccount(p.facility) : p.payer, p.escrow, p.partItem,
                Repair::partsPrice + Repair::completionWage};
    break;
  }
  }
  if (recovery.material == none || usableConstructionMaterials(recovery.material))
    return {};
  return recovery;
}
void World::replaceConstructionMaterials(Id actor, CrewContractKind kind, Id work, Money topUp) {
  auto recovery = constructionRecovery(kind, work);
  if (!recovery)
    throw std::runtime_error("structure.error.replacement_materials");
  Id payer = recovery->payer;
  if (!controlsConstructionFunds(actor, payer))
    throw std::runtime_error("structure.error.permission");
  if (topUp < 0 || topUp < recovery->replacementCost - accounts[recovery->escrow].balance)
    throw std::runtime_error("structure.error.funds");
  if (topUp > 0)
    topUpConstruction(actor, kind, work, topUp);
  retireConstructionMaterials(recovery->material, true);
  switch (kind) {
  case CrewContractKind::Facility: {
    auto &p = projects[work];
    p.materialItem = none;
    p.materialsDelivered = false;
    p.workAt = -1;
    p.blocked.clear();
    break;
  }
  case CrewContractKind::Housing: {
    auto &p = housingWorks[work];
    p.material = none;
    p.supplied = false;
    p.workedAt = -1;
    p.blocked.clear();
    break;
  }
  case CrewContractKind::Expansion: {
    auto &p = expansions[work];
    p.material = none;
    p.supplied = false;
    p.workAt = -1;
    break;
  }
  case CrewContractKind::Repair: {
    auto &p = repairs[work];
    p.spent = p.supplySpent();
    p.partItem = none;
    p.parts = false;
    p.workedAt = -1;
    break;
  }
  }
  for (auto &crew : crewContracts)
    if (crew.active && crew.kind == kind && crew.work == work)
      crew.attendance.clear();
}
void World::topUpConstruction(Id actor, CrewContractKind kind, Id work, Money amount) {
  auto order = constructionSettlement(kind, work);
  if (!order || order->cancelled || order->escrow == none ||
      !controlsConstructionFunds(actor, order->payer))
    throw std::runtime_error("structure.error.permission");
  Money *budget;
  switch (kind) {
  case CrewContractKind::Facility: {
    auto &p = projects[work];
    if (p.state != ProjectState::Funded && p.state != ProjectState::Working)
      throw std::runtime_error("structure.error.permission");
    budget = &p.budget;
    break;
  }
  case CrewContractKind::Housing: budget = &housingWorks[work].budget; break;
  case CrewContractKind::Expansion: budget = &expansions[work].budget; break;
  case CrewContractKind::Repair: budget = &repairs[work].budget; break;
  default: throw std::runtime_error("structure.error.permission");
  }
  if (amount <= 0 || amount > 1000000000000LL - *budget)
    throw std::runtime_error("structure.error.offer");
  pay(order->payer, order->escrow, amount, "construction-work-top-up");
  *budget += amount;
}
bool World::controlsConstructionFunds(Id actor, Id payer) const {
  const auto &r = residents.at(actor);
  return r.alive && r.present && r.age >= 18 &&
         (r.account == payer || (actor == dormOwner && payer == dormAccount) ||
          directsCompany(actor, companyForAccount(payer), true));
}
std::optional<ConstructionSettlement> World::constructionSettlement(CrewContractKind kind,
                                                                     Id id) const {
  switch (kind) {
  case CrewContractKind::Facility: {
    const auto &p = projects.at(id);
    if (p.state == ProjectState::Completed && !p.cancelled)
      return {};
    return ConstructionSettlement{projectPayer(id), p.escrow, p.worker, p.source, p.materialItem,
                                  p.materials, Money(p.materials) * 20000, p.cancelled};
  }
  case CrewContractKind::Housing: {
    const auto &p = housingWorks.at(id);
    if ((p.state == ProjectState::Completed && !p.cancelled) ||
        p.state == ProjectState::AwaitingConsent)
      return {};
    return ConstructionSettlement{p.payer, p.escrow, p.worker, p.workshop, p.material,
                                  HousingWork::materialUnits,
                                  Money(HousingWork::materialUnits) * 20000, p.cancelled};
  }
  case CrewContractKind::Expansion: {
    const auto &p = expansions.at(id);
    if (p.complete && !p.cancelled)
      return {};
    return ConstructionSettlement{p.owner, p.escrow, p.worker, p.workshop, p.material,
                                  p.materials, Money(p.materials) * 20000, p.cancelled};
  }
  case CrewContractKind::Repair: {
    const auto &p = repairs.at(id);
    if (p.complete && !p.cancelled)
      return {};
    return ConstructionSettlement{p.payer == none ? operatingAccount(p.facility) : p.payer,
                                  p.escrow, p.worker, p.workshop, p.partItem, 1,
                                  Repair::partsPrice, p.cancelled};
  }
  }
  return {};
}
void World::cancelConstruction(Id actor, CrewContractKind kind, Id id) {
  const auto order = constructionSettlement(kind, id);
  if (!order || order->cancelled || !controlsConstructionFunds(actor, order->payer))
    throw std::runtime_error("structure.error.permission");
  if (order->escrow != none)
    pay(order->escrow, order->payer, accounts[order->escrow].balance, "construction-cancel-refund");
  for (const auto &crew : crewContracts)
    if (crew.active && crew.kind == kind && crew.work == id)
      releaseCrewContract(crew.id);
  if (order->worker != none) {
    auto &worker = residents[order->worker];
    bool constructionTask = worker.task == TaskKind::ConstructionPickup ||
                            worker.task == TaskKind::ConstructionDrop;
    bool attending = worker.routine.workSince < 0 &&
                     (worker.activity == Activity::Working || worker.activity == Activity::Walking) &&
                     (worker.task == TaskKind::None || worker.task == TaskKind::Work);
    if ((constructionTask || attending) && worker.lift == none && worker.ladder < 0 &&
        !climbing(worker.id)) {
      stopWalking(worker.id);
      worker.activity = Activity::Idle;
    }
  }
  retireConstructionMaterials(order->material, !usableConstructionMaterials(order->material));
  switch (kind) {
  case CrewContractKind::Facility: {
    auto &p = projects[id];
    auto &facility = facilities[p.facility];
    p.payer = order->payer;
    p.worker = none;
    p.state = ProjectState::Completed;
    p.cancelled = true;
    p.workAt = -1;
    p.blocked.clear();
    if (p.newConstruction) {
      facility.open = false;
      facility.demolished = true;
      invalidateGeometry(facility.floor);
    } else if (p.demolition && p.openBeforeDemolition >= 0 && !facility.demolished) {
      facility.open = p.openBeforeDemolition != 0;
      serve(facility.id);
    }
    break;
  }
  case CrewContractKind::Housing: {
    auto &p = housingWorks[id];
    p.worker = none;
    p.state = ProjectState::Completed;
    p.cancelled = true;
    p.workedAt = -1;
    p.blocked.clear();
    invalidateGeometry(p.floor);
    break;
  }
  case CrewContractKind::Expansion: {
    auto &p = expansions[id];
    p.worker = none;
    p.complete = p.cancelled = true;
    p.workAt = -1;
    break;
  }
  case CrewContractKind::Repair: {
    auto &p = repairs[id];
    p.payer = order->payer;
    p.worker = none;
    p.complete = p.cancelled = true;
    p.workedAt = -1;
    break;
  }
  }
}
void World::collectConstructionSalvage(Id worker, CrewContractKind kind, Id id) {
  const auto order = constructionSettlement(kind, id);
  const auto &r = residents.at(worker);
  if (!order || !order->cancelled || order->workshop == none ||
      (r.role != Role::Builder && r.role != Role::Repairer) ||
      !(controlsConstructionFunds(worker, order->payer) || r.jobSite == order->workshop) ||
      !usableConstructionMaterials(order->material) || items[order->material].reservedAt != none ||
      !recoverConstructionMaterials(worker, order->material))
    throw std::runtime_error("structure.error.salvage");
}
void World::returnConstructionSalvage(Id worker, CrewContractKind kind, Id id) {
  const auto order = constructionSettlement(kind, id);
  const auto &r = residents.at(worker);
  if (!order || !order->cancelled || order->workshop == none || !r.alive || !r.present ||
      inCustody(worker) || !usableConstructionMaterials(order->material) ||
      items[order->material].reservedAt != none || items[order->material].carrier != worker ||
      r.carrying != order->material || !operational(order->workshop) ||
      !near(worker, facilities[order->workshop].pos) ||
      accounts[operatingAccount(order->workshop)].balance < order->buyback)
    throw std::runtime_error("structure.error.salvage");
  pay(operatingAccount(order->workshop), order->payer, order->buyback, "construction-material-buyback");
  facilities[order->workshop].stock += order->units;
  retireConstructionMaterials(order->material, true);
}
Id World::constructionTool(Id worker) const {
  const auto &r = residents.at(worker);
  for (Id id : r.items) {
    const auto &item = items[id];
    if (item.kind == ItemKind::Tools && item.owner == r.account && item.carrier == worker &&
        !item.consumed && item.durability > 0)
      return id;
  }
  return none;
}
bool World::buyWorkshopTool(Id worker, Id workshop, Id escrow) {
  auto &r = residents.at(worker);
  auto &shop = facilities.at(workshop);
  if (!r.alive || !r.present || !onShift(worker) || inCustody(worker) ||
      (r.role != Role::Builder && r.role != Role::Repairer) || shop.kind != FacilityKind::Workshop ||
      !operational(workshop) || !near(worker, shop.pos, 3) || shop.stock < 1 ||
      accounts.at(escrow).balance < workshopToolPrice || constructionTool(worker) != none)
    return false;
  Item tool;
  tool.id = Id(items.size());
  tool.kind = ItemKind::Tools;
  tool.owner = r.account;
  tool.carrier = worker;
  tool.pos = position(worker);
  pay(escrow, operatingAccount(workshop), workshopToolPrice, "construction-workshop-tool");
  --shop.stock;
  items.push_back(tool);
  r.items.push_back(tool.id);
  return true;
}
std::vector<Vec3> World::constructionStandingPlaces(Vec3 site, std::size_t count,
                                                    bool includeSite,
                                                    const std::vector<Obstacle> &installation) const {
  std::vector<Vec3> places;
  if (count == 0)
    return places;
  places.reserve(count);
  auto clear = [&](Vec3 point) {
    // The full attendance radius needs to stay clear of the completed work.
    return clearPosition(point) &&
           std::none_of(installation.begin(), installation.end(),
                        [&](const Obstacle &plot) { return overlaps(point, plot, 1.13f); });
  };
  if (includeSite && clear(site))
    places.push_back(site);
  for (float radius : {2.5f, 4.5f, 6.5f})
    for (int direction = 0; direction < 8 && places.size() < count; ++direction) {
      float angle = float(direction) * .7853981634f;
      Vec3 point = site + Vec3{std::cos(angle) * radius, 0, std::sin(angle) * radius};
      if (clear(point) &&
          std::none_of(places.begin(), places.end(),
                       [&](Vec3 other) { return length(point - other) < 1.9f; }))
        places.push_back(point);
    }
  return places;
}
Money World::expansionQuote(int floor, int width, int depth) const {
  if (config.layoutVersion < 2 || floor < 0 || floor >= config.floors || width < 96 || depth < 72 ||
      width > 2048 || depth > 2048)
    throw std::runtime_error("build.error.dimensions");
  auto current = layout(floor);
  int oldW = int(current.halfWidth() * 2), oldD = int(current.halfDepth() * 2);
  if (!floorPlans[floor].deck)
    throw std::runtime_error("structure.error.floor");
  if (width < oldW || depth < oldD || (width == oldW && depth == oldD))
    throw std::runtime_error("build.error.expand_area");
  return (Money(width) * depth - Money(oldW) * oldD) * 3500;
}
ConstructionQuote World::surveyExpansion(Id actor, int floor, int width, int depth) const {
  if (actor != dormOwner && config.mode != Mode::Cheat)
    throw std::runtime_error("structure.error.permission");
  if (!residents.at(actor).alive || !residents[actor].present)
    throw std::runtime_error("structure.error.permission");
  for (auto &p : expansions)
    if (p.floor == floor && !p.complete)
      throw std::runtime_error("structure.error.busy");
  if (structuralFloorLocked(floor))
    throw std::runtime_error("structure.error.busy");
  Money budget = expansionQuote(floor, width, depth);
  Id workshop = nearestAt({0, floor * 3.f, 0}, FacilityKind::Workshop);
  if (workshop == none)
    throw std::runtime_error("structure.error.workshop");
  Id payer = actor == dormOwner ? dormAccount : residents[actor].account;
  auto l = layout(floor);
  Vec3 site = accessible({l.halfWidth() - 4, floor * 3.f, l.halfDepth() - 8});
  if (slabWorkOverlaps(floor, {site - Vec3{2, 0, 2}, site + Vec3{2, 2.7f, 2}}))
    throw std::runtime_error("structure.error.busy");
  checkInteriorEgress(floor, site);
  double areaAdded = double(budget) / 3500;
  return {payer, workshop, budget, 0, std::max(1, int(std::ceil(areaAdded / 256))),
          areaAdded * 1.8, site, width, depth};
}
Id World::commissionExpansion(Id actor, int floor, int width, int depth,
                              const ConstructionQuote *expected) {
  const auto quote = surveyExpansion(actor, floor, width, depth);
  checkConstructionFunding(quote, expected);
  Expansion p;
  p.id = Id(expansions.size());
  p.owner = quote.payer;
  p.contractor = facilities[quote.workshop].owner;
  p.workshop = quote.workshop;
  p.supplied = false;
  p.materials = quote.materials;
  p.floor = floor;
  p.width = width;
  p.depth = depth;
  p.budget = quote.budget;
  p.escrow = account("Floor expansion escrow");
  p.totalWork = p.remaining = quote.work;
  p.site = quote.site;
  pay(quote.payer, p.escrow, quote.budget, "expansion-funding");
  expansions.push_back(p);
  return p.id;
}
void World::assignExpansion(Id worker, Id id) {
  auto &r = residents.at(worker);
  auto &p = expansions.at(id);
  if (p.material != none && !usableConstructionMaterials(p.material))
    throw std::runtime_error("structure.error.replacement_materials");
  if (!r.alive || !r.present || r.role != Role::Builder || builderCommitted(worker) ||
      r.carrying != none || p.worker != none || p.complete)
    throw std::runtime_error("Construction worker unavailable");
  for (auto &other : expansions)
    if (other.worker == worker && !other.complete)
      throw std::runtime_error("Worker already has a construction contract");
  travel(worker, expansionDestination(id), TaskKind::None, none);
  p.worker = worker;
  r.employer = p.contractor;
}
Vec3 World::expansionDestination(Id id) const {
  const auto &p = expansions.at(id);
  if (!p.supplied) {
    if (p.material == none)
      return facilities.at(p.workshop).pos + Vec3{0, 0, 1.6f};
    if (items.at(p.material).carrier != p.worker)
      return items.at(p.material).pos;
  }
  return p.site;
}
void World::beginExpansionWork(Id worker, Id id) {
  auto &p = expansions.at(id);
  auto &r = residents.at(worker);
  if (p.material != none && !usableConstructionMaterials(p.material))
    throw std::runtime_error("structure.error.replacement_materials");
  if (p.complete || p.worker != worker || !canAttendConstruction(worker, Role::Builder) ||
      !near(worker, expansionDestination(id), 2))
    throw std::runtime_error("structure.error.attend");
  if (p.workAt < 0 && p.supplied)
    p.workAt = time;
  r.activity = Activity::Working;
}
void World::workExpansion(Id id, double seconds) {
  auto &p = expansions.at(id);
  if (!std::isfinite(seconds) || seconds < 0 || seconds > 3600)
    throw std::runtime_error("Invalid construction interval");
  if (p.complete || p.worker == none)
    return;
  auto &r = residents[p.worker];
  if ((p.material != none && !usableConstructionMaterials(p.material)) ||
      !canAttendConstruction(r.id, Role::Builder) ||
      !near(r.id, expansionDestination(id), 2) || r.activity != Activity::Working) {
    p.workAt = -1;
    return;
  }
  if (!p.supplied) {
    p.workAt = -1;
    if (p.material == none) {
      Money cost = Money(p.materials) * 20000;
      p.material = buyConstructionMaterials(r.id, p.workshop, p.owner, p.escrow, p.workshop,
                                            p.materials, cost, "expansion-materials");
      if (p.material == none)
        return;
      p.paid += cost;
      travel(r.id, p.site, TaskKind::None, none);
    } else if (items[p.material].carrier != r.id) {
      if (!recoverConstructionMaterials(r.id, p.material))
        return;
      travel(r.id, p.site, TaskKind::None, none);
    } else if (near(r.id, p.site, 2) && unloadConstructionMaterials(r.id, p.material, p.site)) {
      p.supplied = true;
      p.workAt = time;
    }
    return;
  }
  if (p.workAt < 0) {
    p.workAt = time;
    return;
  }
  seconds = std::min({seconds, p.remaining, std::max(0.0, time - p.workAt)});
  p.workAt = time;
  double remaining = p.remaining - seconds;
  Money earned = remaining == 0 ? p.budget : Money(p.budget * (1 - remaining / p.totalWork));
  Money payout = std::max(Money(0), earned - p.paid);
  Money wage = Money(std::ceil(seconds / 3600 * r.hourlyWage));
  if (payout > accounts[p.escrow].balance || wage - payout > accounts[p.contractor].balance)
    return;
  pay(p.escrow, p.contractor, payout, "construction-progress");
  p.paid += payout;
  pay(p.contractor, r.account, wage, "construction-wage");
  p.remaining = remaining;
  if (p.remaining == 0) {
    floorPlans.at(p.floor).width = p.width;
    floorPlans.at(p.floor).depth = p.depth;
    p.complete = true;
    if (p.material != none) {
      items[p.material].consumed = true;
      items[p.material].reservedAt = none;
    }
    r.activity = Activity::Idle;
    invalidateGeometry(p.floor);
    log("construction.expanded", r.id, p.floor);
  }
}

void World::invalidateGeometry(int floor) {
  ++geometryRevision;
  obstacles.erase(floor);
  navGrids.erase(floor);
  std::erase_if(obstacleCells, [&](const auto &cell) { return int(cell.first >> 26) == floor; });
}
Obstacle World::bedPlot(Vec3 pos) const {
  return {pos + Vec3{-1.4f, 0, -2.f}, pos + Vec3{1.4f, 2.7f, 2.f}};
}
Obstacle World::facilityPlot(Vec3 pos) const {
  return {pos + Vec3{-5.5f, 0, -2.5f}, pos + Vec3{5.5f, 2.7f, 11.5f}};
}
std::vector<Obstacle> World::facilityFixtures(const Facility &f) const {
  std::vector<Obstacle> fixtures;
  if (f.kind == FacilityKind::Ramp || f.kind == FacilityKind::FreightLift)
    return fixtures;
  auto add = [&](Vec3 pos, Vec3 size) {
    fixtures.push_back({pos - size * .5f, pos + size * .5f});
  };
  add(f.pos + Vec3{0, .6f, 0}, {1.9f, 1.2f, 1.3f});
  if (f.kind == FacilityKind::Locker)
    for (int slot = 0; slot < f.stations; ++slot)
      add(servicePosition(f.id, slot) + Vec3{0, .6f, -.6f}, {.9f, 1.2f, .5f});
  if (f.kind == FacilityKind::Washbasin)
    for (int station = 0; station < std::min(16, f.stations); ++station)
      add(servicePosition(f.id, station) + Vec3{0, .46f, -.65f}, {.65f, .92f, .53f});
  return fixtures;
}
void World::checkInteriorEgress(int floor, Vec3 from) const {
  auto here = layout(floor);
  if (floor == 0)
    try {
      floorPath(from, here.entrance(), false);
      return;
    } catch (const std::runtime_error &) {
    }
  for (int ladder = 0; ladder < here.ladderCount(); ++ladder)
    try {
      floorPath(from, here.landing(ladder, floor * 3.f), false);
      return;
    } catch (const std::runtime_error &) {
    }
  throw std::runtime_error("structure.error.egress");
}
void World::checkPlotContents(const Obstacle &plot, Id material, bool people) const {
  if (people)
    for (const auto &r : residents)
      if (r.alive && r.present && overlaps(position(r.id), plot))
        throw std::runtime_error("structure.error.occupied");
  for (const auto &item : items)
    if (item.id != material && !item.consumed && item.carrier == none && item.storedAt == none &&
        overlaps(item.pos, plot, .1f, .25f))
      throw std::runtime_error("structure.error.contents");
  for (const auto &body : remains)
    if (!body.cremated && !body.lost && body.carrier == none && body.storage == none &&
        body.lift == none && body.ambulance == none && overlaps(body.pos, plot, .45f, .4f))
      throw std::runtime_error("structure.error.contents");
  for (const auto &vehicle : vehicles)
    if (std::abs(vehicle.pos.y - plot.min.y) < 1.8f &&
        obstacleSeparation(plot, orientedObstacle(vehicle.pos,
                                                   {vehicleWidth(vehicle.id), 1.8f,
                                                    vehicleLength(vehicle.id)},
                                                   vehicle.yaw)) < .08f)
      throw std::runtime_error("structure.error.contents");
}
void World::checkInteriorPlot(int floor, const Obstacle &plot, Id skipHome, Id skipFacility) const {
  if (!supportedFootprint(layout(floor), plot, floor))
    throw std::runtime_error("structure.error.unsupported");
  if (slabWorkOverlaps(floor, plot))
    throw std::runtime_error("structure.error.busy");
  if (floor == 0 && obstacleClearance(layout(0).entrance(), plot) < 3.f)
    throw std::runtime_error("structure.error.egress");
  for (int ladder = 0; ladder < layout().ladderCount(); ++ladder)
    if (obstacleClearance(layout().landing(ladder, floor * 3.f), plot) < 3.f)
      throw std::runtime_error("structure.error.egress");
  auto ownFixtures = skipFacility == none ? std::vector<Obstacle>{}
                                          : facilityFixtures(facilities[skipFacility]);
  for (const auto &obstacle : floorObstacles(floor))
    if (obstacleSeparation(plot, obstacle) < .08f &&
        std::none_of(ownFixtures.begin(), ownFixtures.end(), [&](const Obstacle &fixture) {
          return length(fixture.min - obstacle.min) < .001f &&
                 length(fixture.max - obstacle.max) < .001f && obstacle.yaw == 0;
        }))
      throw std::runtime_error("structure.error.plot");
  if (auto facilitiesHere = floorFacilities.find(floor); facilitiesHere != floorFacilities.end())
    for (Id id : facilitiesHere->second) {
      const auto &f = facilities[id];
      if (id != skipFacility && !f.demolished && f.kind != FacilityKind::Ramp &&
          f.kind != FacilityKind::FreightLift &&
          obstacleSeparation(plot, facilityPlot(f.pos)) < 0)
        throw std::runtime_error("structure.error.plot");
    }
  for (const auto &work : housingWorks)
    if (work.floor == floor && work.home != skipHome && work.kind == HousingWorkKind::BuildBed &&
        work.state != ProjectState::Completed && obstacleSeparation(plot, bedPlot(work.site)) < 0)
      throw std::runtime_error("structure.error.busy");
  for (const auto &work : structuralWorks)
    if (work.floor == floor && work.kind == StructuralKind::Partition &&
        (work.state == StructuralState::Funded || work.state == StructuralState::Working))
      for (const auto &segment : wallSegments(interiorWalls[work.wall]))
        if (obstacleSeparation(plot, segment) < .08f)
          throw std::runtime_error("structure.error.busy");
}
void World::checkBedPlacement(int floor, Vec3 pos, Id work) const {
  const HousingWork *job = work == none ? nullptr : &housingWorks.at(work);
  checkInteriorPlot(floor, bedPlot(pos), job ? job->home : none, none);
  checkPlotContents(bedPlot(pos), job ? job->material : none);
  if (job)
    checkPlotContents({pos + Vec3{-.59f, 0, -1.25f}, pos + Vec3{.59f, 1.1f, 1.25f}},
                      job->material, true);
  checkInteriorEgress(floor, pos + Vec3{1.25f, 0, 0});
}
void World::checkFacilityPlacement(int floor, Vec3 pos, Id work) const {
  const Project *job = work == none ? nullptr : &projects.at(work);
  const Facility *site = job ? &facilities.at(job->facility) : nullptr;
  if (site && site->demolished)
    throw std::runtime_error("structure.error.changed");
  // A closed construction site already has its own fixture geometry.
  checkInteriorPlot(floor, facilityPlot(pos), none, site ? site->id : none);
  checkPlotContents(facilityPlot(pos), job ? job->materialItem : none);
  if (site)
    for (const auto &fixture : facilityFixtures(*site))
      checkPlotContents(fixture, job->materialItem, true);
  checkInteriorEgress(floor, pos + Vec3{0, 0, -1.6f});
  checkInteriorEgress(floor, pos + Vec3{0, 0, 3.2f});
}
ConstructionQuote World::surveyFacility(Id owner, FacilityKind kind, int floor, Vec3 pos,
                                        int stations, Id company) const {
  const auto &r = residents.at(owner);
  if (!r.alive || !r.present || floor < 0 || floor >= config.floors || stations < 1 ||
      stations > 16 || kind < FacilityKind::Food ||
      (kind > FacilityKind::Washbasin && kind != FacilityKind::Locker))
    throw std::runtime_error("build.error.survey");
  if (!std::isfinite(pos.x) || !std::isfinite(pos.z))
    throw std::runtime_error("build.error.survey");
  if (!floorPlans[floor].deck || structuralFloorLocked(floor))
    throw std::runtime_error("structure.error.floor");
  if (kind == FacilityKind::Parking && stations > 2)
    throw std::runtime_error("traffic.error.parking_plan");
  pos.y = floor * 3.f;
  checkFacilityPlacement(floor, pos);
  Id source = nearestAt(pos, FacilityKind::Workshop);
  if (source == none)
    throw std::runtime_error("structure.error.workshop");
  if (company != none && (!directsCompany(owner, company, true) || kind != FacilityKind::Office))
    throw std::runtime_error("build.error.company");
  Id payer = company != none      ? companies[company].account
             : owner == dormOwner ? dormAccount
                                  : r.account;
  return {payer, source, 300000 + stations * 100000, payer == dormAccount ? 0 : 40000, 3 + stations,
          6 * 3600. + stations * 1800, pos};
}
void World::checkConstructionFunding(const ConstructionQuote &quote,
                                     const ConstructionQuote *expected) const {
  if (expected && *expected != quote)
    throw std::runtime_error("build.error.quote_changed");
  if (accounts[quote.payer].balance < quote.budget + quote.permit)
    throw std::runtime_error("build.error.funding");
}
Id World::commissionFacility(Id owner, FacilityKind kind, int floor, Vec3 pos, int stations,
                             Id company, const ConstructionQuote *expected) {
  const auto quote = surveyFacility(owner, kind, floor, pos, stations, company);
  checkConstructionFunding(quote, expected);
  Facility f;
  f.id = Id(facilities.size());
  f.kind = kind;
  f.owner = quote.payer;
  f.manager = owner;
  f.floor = floor;
  f.pos = quote.site;
  f.open = false;
  f.stations = stations;
  f.stock = 200;
  f.askingPrice = 0;
  f.price = kind == FacilityKind::Parking                                ? 1800
            : (kind == FacilityKind::Food || kind == FacilityKind::Cafe) ? 450
            : kind == FacilityKind::Water                                ? 30
            : kind == FacilityKind::Toilet                               ? 15
            : kind == FacilityKind::Shop                                 ? 800
                                                                         : 100;
  if (kind == FacilityKind::Locker)
    f.price = 500;
  f.duration = kind == FacilityKind::Food     ? 210
               : kind == FacilityKind::Water  ? 40
               : kind == FacilityKind::Toilet ? 270
               : kind == FacilityKind::Shop   ? 90
                                              : 180;
  f.staffRole = kind == FacilityKind::FireStation                          ? Role::Firefighter
                : kind == FacilityKind::Food || kind == FacilityKind::Cafe ? Role::Chef
                : kind == FacilityKind::Morgue || kind == FacilityKind::Crematorium ? Role::Cleaner
                : kind == FacilityKind::Infirmary                                   ? Role::Medic
                : kind == FacilityKind::Shop || kind == FacilityKind::Dealership    ? Role::Vendor
                : kind == FacilityKind::Pool      ? Role::Lifeguard
                : kind == FacilityKind::Cinema    ? Role::Attendant
                : kind == FacilityKind::School    ? Role::Teacher
                : kind == FacilityKind::Reception ? Role::Administrator
                                                  : Role::Unemployed;
  f.staffNeeded = f.staffRole == Role::Unemployed || kind == FacilityKind::FireStation ? 0 : 1;
  if (kind == FacilityKind::Elevator)
    for (int n = floor; n < config.floors && n < floor + 100; n += 10)
      f.stops.push_back(n);
  Project p;
  p.id = Id(projects.size());
  p.owner = owner;
  p.facility = f.id;
  p.budget = quote.budget;
  p.payer = quote.payer;
  p.state = ProjectState::Funded;
  p.newConstruction = true;
  p.source = quote.workshop;
  p.contractor = facilities[quote.workshop].owner;
  p.materials = quote.materials;
  p.remaining = quote.work;
  p.escrow = account("New facility construction escrow");
  pay(quote.payer, p.escrow, quote.budget, "new-facility-construction");
  pay(quote.payer, dormAccount, quote.permit, "business-plot-permit");
  facilities.push_back(f);
  floorFacilities[floor].push_back(f.id);
  projects.push_back(p);
  invalidateGeometry(floor);
  log("build.facility_commissioned", owner, p.id);
  return p.id;
}
void World::collectMaterials(Id worker, Id id) {
  auto &p = projects.at(id);
  auto &r = residents.at(worker);
  if (!p.requiresMaterials() || p.state != ProjectState::Working || p.worker != worker ||
      p.materialsDelivered || r.role != Role::Builder || !r.alive || !r.present ||
      r.carrying != none || !onShift(worker))
    throw std::runtime_error("structure.error.materials");
  if (p.materialItem == none) {
    if (!near(worker, facilities[p.source].pos))
      throw std::runtime_error("structure.error.materials");
    Money cost = Money(p.materials) * 20000;
    p.materialItem = buyConstructionMaterials(worker, p.source, projectPayer(p.id),
                                              p.escrow, p.facility, p.materials, cost,
                                              "construction-materials");
    if (p.materialItem == none)
      throw std::runtime_error("structure.error.materials");
    p.spent += cost;
  } else if (!recoverConstructionMaterials(worker, p.materialItem))
    throw std::runtime_error("structure.error.materials");
  walkToProject(worker, id);
}
void World::deliverMaterials(Id worker, Id id) {
  auto &p = projects.at(id);
  auto &r = residents.at(worker);
  if (!p.requiresMaterials() || p.state != ProjectState::Working || p.worker != worker ||
      p.materialItem == none ||
      !near(worker, facilities[p.facility].pos) ||
      !unloadConstructionMaterials(worker, p.materialItem, facilities[p.facility].pos))
    throw std::runtime_error("Carry the materials to the actual construction site");
  p.materialsDelivered = true;
  // Finishing a physical delivery after clock-off does not start an unpaid work shift.
  if (onShift(worker))
    beginProjectWork(worker, id);
  else {
    p.workAt = -1;
    r.activity = Activity::Idle;
  }
}
void World::beginProjectWork(Id worker, Id id) {
  auto &p = projects.at(id);
  auto &r = residents.at(worker);
  if (p.materialItem != none && !usableConstructionMaterials(p.materialItem))
    throw std::runtime_error("structure.error.replacement_materials");
  if (p.worker != worker || p.state != ProjectState::Working ||
      !canAttendConstruction(worker, Role::Builder) || !near(worker, facilities[p.facility].pos) ||
      !p.supplied())
    throw std::runtime_error("structure.error.attend");
  if (p.workAt < 0)
    p.workAt = time;
  r.activity = Activity::Working;
}
} // namespace mega
