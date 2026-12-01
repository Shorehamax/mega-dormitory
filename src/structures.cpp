#include "mega/world.hpp"
#include <algorithm>
#include <numeric>

namespace mega {
namespace {
bool live(const StructuralWork &p) {
  return p.state != StructuralState::Completed && p.state != StructuralState::Cancelled;
}
bool adult(const World &w, Id id) {
  const auto &r = w.residents.at(id);
  return r.alive && r.present && r.age >= 18;
}
bool controls(const World &w, Id actor, Id shop) {
  const auto &f = w.facilities.at(shop);
  return w.residents.at(actor).account == f.owner ||
         w.directsCompany(actor, w.companyForAccount(f.owner), true);
}
bool freeWorker(const World &w, Id id, Id parcel = none) {
  const auto &r = w.residents.at(id);
  return adult(w, id) && r.role == Role::Builder && !r.surrendered &&
         (r.carrying == none || (parcel != none && r.carrying == parcel)) &&
         r.bodyCarrying == none && r.lift == none && r.ambulance == none && r.vehicle == none &&
         r.carriedBy == none && r.medicalDuty == none && !w.looseBodies.contains(id) &&
         r.activity != Activity::Jailed && r.activity != Activity::Restrained &&
         r.activity != Activity::Escorted && r.activity != Activity::Fighting;
}
Id scheduledHauler(const World &w, const ConstructionTeam &team, const StructuralWork &work) {
  if (work.material != none) {
    Id carrier = w.items[work.material].carrier;
    if (carrier != none)
      return team.members.contains(carrier) ? carrier : none;
  }
  auto available = [&](Id worker) {
    return w.onShift(worker) && freeWorker(w, worker);
  };
  if (team.members.contains(work.hauler) && available(work.hauler))
    return work.hauler;
  if (team.foreman != none && w.residents[team.foreman].automatic && available(team.foreman))
    return team.foreman;
  for (Id worker : team.members)
    if (w.residents[worker].automatic && available(worker))
      return worker;
  return team.members.contains(work.hauler) ? work.hauler : team.foreman;
}
void manager(const World &w, Id actor) {
  if (!adult(w, actor) || (actor != w.dormOwner && w.config.mode != Mode::Cheat))
    throw std::runtime_error("structure.error.permission");
}
bool intersects(const Obstacle &a, const Obstacle &b, float margin = 0) {
  return obstacleSeparation(a, b) < margin;
}
bool validDoor(const InteriorWall &wall) {
  return std::isfinite(wall.doorWidth) && std::isfinite(wall.doorOffset) &&
         (!wall.door || (wall.doorWidth >= 1.1f && wall.doorWidth <= 4.f &&
                         std::abs(wall.doorOffset) + wall.doorWidth / 2 + .3f <=
                             length(wall.b - wall.a) / 2));
}
bool crossesWall(const World &w, const Resident &r, const InteriorWall &wall) {
  auto parts = w.wallSegments(wall);
  for (std::size_t i = 1; i < r.route.size(); ++i) {
    const auto &from = r.route[i - 1];
    const auto &to = r.route[i];
    if (to.time < w.time || std::abs(from.p.y - wall.floor * 3.f) > .1f ||
        std::abs(to.p.y - from.p.y) > .1f)
      continue;
    for (const auto &part : parts) {
      if (part.min.y > from.p.y + 1.75f)
        continue;
      if (segmentHitsObstacle(from.p + Vec3{0, .8f, 0}, to.p + Vec3{0, .8f, 0}, part, .3f))
        return true;
    }
  }
  return false;
}
StructuralWork plan(World &w, Id actor, int floor, StructuralKind kind) {
  manager(w, actor);
  if (w.config.layoutVersion < 2 || floor < 0 || floor >= w.config.floors)
    throw std::runtime_error("structure.error.floor");
  StructuralWork p;
  p.id = Id(w.structuralWorks.size());
  p.actor = actor;
  p.payer = actor == w.dormOwner ? w.dormAccount : w.residents[actor].account;
  p.floor = floor;
  p.kind = kind;
  p.workshop = w.nearestAt({0, floor * 3.f, 0}, FacilityKind::Workshop);
  if (p.workshop == none)
    throw std::runtime_error("structure.error.workshop");
  return p;
}
} // namespace

bool World::structuralFloorLocked(int floor) const {
  return std::any_of(structuralWorks.begin(), structuralWorks.end(), [&](const StructuralWork &p) {
    return p.floor == floor && live(p) && p.state != StructuralState::Proposed &&
           (p.kind == StructuralKind::RemoveFloor || p.kind == StructuralKind::RestoreFloor);
  });
}
std::vector<Obstacle> World::wallSegments(const InteriorWall &w) const {
  Vec3 middle = (w.a + w.b) * .5f;
  float span = length(w.b - w.a);
  Vec3 direction = (w.b - w.a) * (1 / span);
  float yaw = std::atan2(direction.z, direction.x);
  std::vector<Obstacle> out;
  auto add = [&](float from, float to, float bottom, float height) {
    Vec3 center = middle + direction * ((from + to) / 2) + Vec3{0, bottom + height / 2, 0};
    out.push_back(orientedObstacle(center, {to - from, height, .18f}, yaw));
  };
  if (w.door) {
    float left = w.doorOffset - w.doorWidth / 2, right = w.doorOffset + w.doorWidth / 2;
    add(-span / 2, left, 0, 2.7f);
    add(right, span / 2, 0, 2.7f);
    add(left, right, 2.15f, .55f);
  } else
    add(-span / 2, span / 2, 0, 2.7f);
  return out;
}
void World::checkPartition(Id id, Id replaces) {
  auto &wall = interiorWalls.at(id);
  if (!validDoor(wall))
    throw std::runtime_error("structure.error.door_dimensions");
  if (replaces != none) {
    const auto &old = interiorWalls.at(replaces);
    if (!old.active || old.owner != wall.owner || old.floor != wall.floor ||
        length(old.a - wall.a) > .001f || length(old.b - wall.b) > .001f)
      throw std::runtime_error("structure.error.changed");
  }
  Vec3 along = wall.b - wall.a;
  auto footprint = orientedObstacle((wall.a + wall.b) * .5f + Vec3{0, 1.35f, 0},
                                    {length(along), 2.7f, .18f}, std::atan2(along.z, along.x));
  if (!supportedFootprint(layout(wall.floor), footprint, wall.floor))
    throw std::runtime_error("structure.error.unsupported");
  if (wall.floor == 0 && obstacleClearance(layout(0).entrance(), footprint) < 3.f)
    throw std::runtime_error("structure.error.egress");
  for (int ladder = 0; ladder < layout().ladderCount(); ++ladder)
    if (obstacleClearance(layout().landing(ladder, wall.floor * 3.f), footprint) < 3)
      throw std::runtime_error("structure.error.egress");
  bool prior = wall.active;
  wall.active = false;
  if (replaces != none)
    interiorWalls[replaces].active = false;
  invalidateGeometry(wall.floor);
  try {
    for (const auto &segment : wallSegments(wall)) {
      if (slabWorkOverlaps(wall.floor, segment))
        throw std::runtime_error("structure.error.busy");
      for (const auto &existing : floorObstacles(wall.floor))
        if (intersects(segment, existing, .08f)) {
          bool joint = false;
          for (const auto &other : interiorWalls)
            if (other.id != wall.id && other.active && other.floor == wall.floor)
              for (const auto &part : wallSegments(other))
                if (length(part.min - existing.min) < .001f &&
                    length(part.max - existing.max) < .001f &&
                    std::abs(part.yaw - existing.yaw) < .001f &&
                    (std::abs(std::sin(segment.yaw - part.yaw)) > .001f ||
                     obstacleSeparation(segment, part) >= -.01f))
                  joint = true; // Corner or seam, rather than overlapping parallel walls.
          if (!joint)
            throw std::runtime_error("structure.error.plot");
        }
      for (Id fid : floorFacilities[wall.floor]) {
        const auto &f = facilities[fid];
        if (!f.demolished && intersects(segment, facilityPlot(f.pos)))
          throw std::runtime_error("structure.error.plot");
      }
      for (const auto &work : housingWorks)
        if (work.floor == wall.floor && work.kind == HousingWorkKind::BuildBed &&
            work.state != ProjectState::Completed && intersects(segment, bedPlot(work.site)))
          throw std::runtime_error("structure.error.busy");
    }
    wall.active = true;
    invalidateGeometry(wall.floor);
    auto escape = [&](Vec3 from) { checkInteriorEgress(wall.floor, from); };
    for (Id home : floorHomes[wall.floor])
      if (housing[home].active)
        escape(homePosition(home) + Vec3{1.25f, 0, 0});
    for (Id fid : floorFacilities[wall.floor])
      if (!facilities[fid].demolished)
        escape(facilities[fid].pos + Vec3{1.6f, 0, 0});
    for (const auto &r : residents)
      if (r.alive && r.present && std::abs(position(r.id).y - wall.floor * 3.f) < .1f &&
          r.ladder < 0 && r.lift == none && r.ambulance == none && r.carriedBy == none)
        escape(position(r.id));
    wall.active = prior;
    if (replaces != none)
      interiorWalls[replaces].active = true;
    invalidateGeometry(wall.floor);
  } catch (...) {
    wall.active = prior;
    if (replaces != none)
      interiorWalls[replaces].active = true;
    invalidateGeometry(wall.floor);
    throw;
  }
}
Id World::proposePartition(Id actor, int floor, Vec3 a, Vec3 b, bool door, float doorWidth,
                           float doorOffset, Id replaces) {
  auto p = plan(*this, actor, floor, StructuralKind::Partition);
  a.y = b.y = floor * 3.f;
  if (!std::isfinite(a.x) || !std::isfinite(a.z) || !std::isfinite(b.x) || !std::isfinite(b.z) ||
      length(b - a) < 2.5f || length(b - a) > 64 || !floorPlans[floor].deck ||
      structuralFloorLocked(floor))
    throw std::runtime_error("structure.error.plot");
  InteriorWall wall{Id(interiorWalls.size()), p.payer, floor, a, b, door, false};
  wall.doorWidth = doorWidth;
  wall.doorOffset = doorOffset;
  if (replaces != none) {
    const auto &old = interiorWalls.at(replaces);
    if (!old.active || old.owner != p.payer)
      throw std::runtime_error("structure.error.permission");
    for (const auto &work : structuralWorks)
      if (live(work) && (work.wall == replaces || work.replacesWall == replaces))
        throw std::runtime_error("structure.error.busy");
    if (old.door == door && (!door || (old.doorWidth == doorWidth && old.doorOffset == doorOffset)))
      throw std::runtime_error("structure.error.unchanged");
  }
  interiorWalls.push_back(wall);
  try {
    checkPartition(wall.id, replaces);
    Vec3 direction = normalized(b - a);
    Vec3 normal{-direction.z * 1.5f, 0, direction.x * 1.5f};
    p.site = accessible((a + b) * .5f + normal);
  } catch (...) {
    interiorWalls.pop_back();
    throw;
  }
  p.workshop = nearestAt(p.site, FacilityKind::Workshop);
  p.wall = wall.id;
  p.replacesWall = replaces;
  p.budget = 200000 + Money(std::ceil(length(b - a) * 25000));
  p.total = p.remaining = 1800 + length(b - a) * 300;
  structuralWorks.push_back(p);
  log("structure.proposed", actor, p.id);
  return p.id;
}
Id World::proposeDoorwayEdit(Id actor, Id id, bool door, float width, float offset) {
  const auto &wall = interiorWalls.at(id);
  return proposePartition(actor, wall.floor, wall.a, wall.b, door, width, offset, id);
}
Id World::proposePartitionRemoval(Id actor, Id id) {
  const auto &wall = interiorWalls.at(id);
  auto p = plan(*this, actor, wall.floor, StructuralKind::RemovePartition);
  if (wall.owner != p.payer && actor != dormOwner)
    throw std::runtime_error("structure.error.permission");
  if (!wall.active || structuralFloorLocked(wall.floor))
    throw std::runtime_error("structure.error.plot");
  for (const auto &q : structuralWorks)
    if ((q.wall == id || q.replacesWall == id) && live(q))
      throw std::runtime_error("structure.error.busy");
  p.wall = id;
  p.site = accessible((wall.a + wall.b) * .5f + Vec3{1.5f, 0, 1.5f});
  p.workshop = nearestAt(p.site, FacilityKind::Workshop);
  p.budget = 80000 + Money(length(wall.b - wall.a) * 5000);
  p.total = p.remaining = 900 + length(wall.b - wall.a) * 120;
  structuralWorks.push_back(p);
  return p.id;
}
bool World::floorCleared(int floor, Id except) const {
  for (const auto &[section, item] : floorPlans[floor].slabDebris)
    if (!items[item].consumed)
      return false;
  for (const auto &road : roads)
    if (road.active && floor >= road.from && floor <= road.to)
      return false;
  auto level = layout(floor);
  for (const auto &vehicle : vehicles)
    if (std::abs(vehicle.pos.y - floor * 3.f) < 1.8f &&
        std::abs(vehicle.pos.x) <= level.halfWidth() &&
        std::abs(vehicle.pos.z) <= level.halfDepth())
      return false;
  for (const auto &h : housing)
    if (h.floor == floor && h.active)
      return false;
  for (const auto &f : facilities)
    if (f.floor == floor && !f.demolished)
      return false;
  for (const auto &w : interiorWalls)
    if (w.floor == floor && w.active)
      return false;
  for (const auto &p : projects)
    if (facilities[p.facility].floor == floor && p.state != ProjectState::Completed)
      return false;
  for (const auto &p : housingWorks)
    if (p.floor == floor && p.state != ProjectState::Completed)
      return false;
  for (const auto &p : expansions)
    if (p.floor == floor && !p.complete)
      return false;
  for (const auto &p : structuralWorks)
    if (p.floor == floor && p.id != except && live(p))
      return false;
  for (const auto &r : residents)
    if (r.alive && r.present && !r.route.empty() &&
        std::abs(r.route.back().p.y - floor * 3.f) < .1f)
      return false;
  for (const auto &r : residents)
    if (r.alive && r.present && std::abs(position(r.id).y - floor * 3.f) < 2.5f && r.ladder < 0 &&
        !climbing(r.id) && r.lift == none && r.ambulance == none)
      return false;
  for (const auto &i : items)
    if (!i.consumed && i.carrier == none && std::abs(i.pos.y - floor * 3.f) < .2f)
      return false;
  for (const auto &b : remains)
    if (!b.lost && !b.cremated && b.carrier == none && std::abs(b.pos.y - floor * 3.f) < 2.5f)
      return false;
  for (const auto &[id, journey] : liftJourneys) {
    if (journey.destination == floor || std::abs(position(id).y - floor * 3.f) < .2f)
      return false;
  }
  for (const auto &car : lifts) {
    for (const auto &call : car.calls)
      if (call.from == floor || call.to == floor)
        return false;
    for (const auto &passenger : car.passengers)
      if (passenger.destination == floor)
        return false;
  }
  return true;
}
Id World::proposeFloorChange(Id actor, int floor, bool restore) {
  auto p = plan(*this, actor, floor,
                restore ? StructuralKind::RestoreFloor : StructuralKind::RemoveFloor);
  if (floor == 0 || floorPlans[floor].deck == restore)
    throw std::runtime_error("structure.error.floor");
  for (const auto &q : structuralWorks)
    if (q.floor == floor && live(q) &&
        (q.kind == StructuralKind::RemoveFloor || q.kind == StructuralKind::RestoreFloor))
      throw std::runtime_error("structure.error.busy");
  int support = floor - 1;
  while (support > 0 && !floorPlans[support].deck)
    --support;
  p.site = layout(support).landing(0, support * 3.f);
  p.workshop = nearestAt(p.site, FacilityKind::Workshop);
  p.budget = Money(floorPlans[floor].width) * floorPlans[floor].depth * (restore ? 3500 : 600);
  p.total = p.remaining = std::max(3600., double(floorPlans[floor].width) *
                                              floorPlans[floor].depth * (restore ? .36 : .06));
  structuralWorks.push_back(p);
  log("structure.proposed", actor, p.id);
  return p.id;
}
Id World::proposeSlabWork(Id actor, int floor, DeckCut opening, bool fill) {
  auto p = plan(*this, actor, floor, fill ? StructuralKind::FillSlab : StructuralKind::CutSlab);
  if (!std::isfinite(opening.x0) || !std::isfinite(opening.x1) || !std::isfinite(opening.z0) ||
      !std::isfinite(opening.z1))
    throw std::runtime_error("structure.error.slab_dimensions");
  p.opening = opening;
  float middle = (opening.x0 + opening.x1) / 2;
  p.site = {middle, floor * 3.f, opening.z1 + 2.5f};
  checkSlabWork(p, false);
  p.workshop = nearestAt(p.site, FacilityKind::Workshop);
  double area = (opening.x1 - opening.x0) * (opening.z1 - opening.z0);
  p.budget = 140000 + Money(std::ceil(area * (fill ? 3500 : 1400)));
  p.total = p.remaining = 1800 + area * (fill ? 63 : 27);
  structuralWorks.push_back(p);
  log("structure.proposed", actor, p.id);
  return p.id;
}

Id World::proposeStructureRecovery(Id actor, int floor, DeckCut section, Id wall) {
  auto p = plan(*this, actor, floor, StructuralKind::RepairStructure);
  p.wall = wall;
  p.opening = section;
  if (wall == none) {
    if (!std::isfinite(section.x0) || !std::isfinite(section.x1) ||
        !std::isfinite(section.z0) || !std::isfinite(section.z1))
      throw std::runtime_error("structure.error.plot");
    float x = (section.x0 + section.x1) * .5f, z = (section.z0 + section.z1) * .5f;
    auto plot = Obstacle{{section.x0, floor * 3.f, section.z0},
                         {section.x1, floor * 3.f + 2.7f, section.z1}};
    for (auto point : {Vec3{x, floor * 3.f, section.z1 + 2.f},
                       Vec3{section.x1 + 2.f, floor * 3.f, z},
                       Vec3{x, floor * 3.f, section.z0 - 2.f},
                       Vec3{section.x0 - 2.f, floor * 3.f, z}})
      if (obstacleClearance(point, plot) >= 1.f && clearPosition(point) &&
          structuralDangerAt(point) == 0) {
        p.site = point;
        break;
      }
    p.total = p.remaining = 4800;
    p.budget = 380000;
  } else {
    const auto &partition = interiorWalls.at(wall);
    p.site = accessible((partition.a + partition.b) * .5f + Vec3{1.4f, 0, 1.4f});
    p.total = p.remaining = 1200 + length(partition.b - partition.a) * 220;
    p.budget = 140000 + Money(length(partition.b - partition.a) * 18000);
  }
  checkStructuralRecovery(p, false);
  p.workshop = nearestAt(p.site, FacilityKind::Workshop);
  if (p.workshop == none)
    throw std::runtime_error("structure.error.workshop");
  structuralWorks.push_back(p);
  log("structure.proposed", actor, p.id);
  return p.id;
}
void World::planFloorClearance(Id actor, Id id) {
  const auto &p = structuralWorks.at(id);
  manager(*this, actor);
  if (p.actor != actor || p.kind != StructuralKind::RemoveFloor ||
      p.state != StructuralState::Proposed)
    throw std::runtime_error("structure.error.permission");
  // Preflight the whole batch before creating any claims or contracts.
  for (const auto &road : roads)
    if (road.active && p.floor >= road.from && p.floor <= road.to)
      throw std::runtime_error("structure.error.clearance");
  for (const auto &f : facilities)
    if (f.floor == p.floor && !f.demolished &&
        (leasedWorkspaces.contains(f.id) || activeFires.contains(f.id) ||
         (f.kind == FacilityKind::Locker && storageFacilityBusy(f.id))))
      throw std::runtime_error("structure.error.clearance");
  for (Id home : floorHomes[p.floor]) {
    const auto &h = housing[home];
    if (!h.active ||
        std::any_of(housingWorks.begin(), housingWorks.end(), [&](const HousingWork &job) {
          return job.home == home && job.state != ProjectState::Completed;
        }))
      continue;
    proposeHomeRemoval(actor, home, std::max(h.arrears, h.rent * 7 + 30000));
  }
  for (Id fid : floorFacilities[p.floor]) {
    const auto &f = facilities[fid];
    if (f.demolished || std::any_of(projects.begin(), projects.end(), [&](const Project &job) {
          return job.facility == fid && job.state != ProjectState::Completed;
        }))
      continue;
    proposeProject(actor, fid, true, 150000);
  }
}
void World::collectStructuralSalvage(Id worker, Id id) {
  auto &p = structuralWorks.at(id);
  auto &r = residents.at(worker);
  if (p.state != StructuralState::Cancelled || p.material == none || !freeWorker(*this, worker) ||
      (worker != p.actor && r.account != p.payer && r.jobSite != p.workshop))
    throw std::runtime_error("structure.error.salvage");
  auto &item = items[p.material];
  if (!usableConstructionMaterials(item.id) || item.reservedAt != none ||
      item.carrier != none || item.owner != p.payer || airborneItems.contains(item.id) ||
      !near(worker, item.pos))
    throw std::runtime_error("structure.error.salvage");
  item.carrier = worker;
  r.carrying = item.id;
}
void World::returnStructuralSalvage(Id worker, Id id) {
  auto &p = structuralWorks.at(id);
  auto &r = residents.at(worker);
  if (p.state != StructuralState::Cancelled || p.material == none || !adult(*this, worker))
    throw std::runtime_error("structure.error.salvage");
  auto &item = items[p.material];
  auto &shop = facilities[p.workshop];
  int units = p.kind == StructuralKind::RepairStructure ? item.quantity : 4;
  Money value = Money(units) * 20000;
  if (!usableConstructionMaterials(item.id) || item.reservedAt != none ||
      item.carrier != worker || r.carrying != item.id ||
      item.owner != p.payer || !operational(shop.id) || !near(worker, shop.pos) ||
      units < 1 || units > 4 || accounts[operatingAccount(shop.id)].balance < value)
    throw std::runtime_error("structure.error.salvage");
  pay(operatingAccount(shop.id), item.owner, value, "construction-material-buyback");
  shop.stock += units;
  item.consumed = true;
  item.carrier = none;
  item.pos = shop.pos;
  r.carrying = none;
}
ConstructionQuote World::structuralWorkQuote(Id id) const {
  const auto &p = structuralWorks.at(id);
  return {p.payer, p.workshop, p.budget, 0, p.shored() ? 3 : 4, p.total, p.site};
}
void World::fundStructuralWork(Id actor, Id id) {
  auto &p = structuralWorks.at(id);
  if (!adult(*this, actor) || actor != p.actor || p.state != StructuralState::Proposed)
    throw std::runtime_error("structure.error.permission");
  manager(*this, actor);
  if (p.kind == StructuralKind::Partition)
    checkPartition(p.wall, p.replacesWall);
  if (p.kind == StructuralKind::CutSlab || p.kind == StructuralKind::FillSlab)
    checkSlabWork(p, false);
  if (p.kind == StructuralKind::RepairStructure)
    checkStructuralRecovery(p, false);
  if (p.kind == StructuralKind::Transport)
    checkRoadSite(p.transport);
  if (p.transport != none && facilities[roads[p.transport].facility].owner != p.payer)
    throw std::runtime_error("structure.error.permission");
  if ((p.kind == StructuralKind::RemoveFloor || p.kind == StructuralKind::RestoreFloor) &&
      !floorCleared(p.floor, p.id))
    throw std::runtime_error("structure.error.clearance");
  const auto quote = structuralWorkQuote(id);
  checkConstructionFunding(quote, nullptr);
  p.escrow = account("Structural construction escrow");
  pay(quote.payer, p.escrow, quote.budget, "structural-work-funding");
  p.state = StructuralState::Funded;
  if (p.transport != none)
    for (int f = roads[p.transport].from; f <= roads[p.transport].to; ++f)
      invalidateGeometry(f);
  p.blocked.clear();
}
void World::topUpStructuralWork(Id actor, Id id, Money amount) {
  auto &work = structuralWorks.at(id);
  if (actor != work.actor || !adult(*this, actor) || !live(work) || work.escrow == none)
    throw std::runtime_error("structure.error.permission");
  manager(*this, actor);
  if (amount <= 0 || amount > 1000000000000LL - work.budget)
    throw std::runtime_error("structure.error.offer");
  pay(work.payer, work.escrow, amount, "structural-work-top-up");
  work.budget += amount;
}
void World::replaceStructuralMaterials(Id actor, Id id, Money topUp) {
  auto &work = structuralWorks.at(id);
  if (actor != work.actor || !adult(*this, actor) || !live(work) || work.escrow == none)
    throw std::runtime_error("structure.error.permission");
  manager(*this, actor);
  if (work.material == none || usableConstructionMaterials(work.material))
    throw std::runtime_error("structure.error.replacement_materials");
  Money cost = Money(structuralWorkQuote(id).materials) * 20000;
  if (topUp < 0 || topUp < cost - accounts[work.escrow].balance)
    throw std::runtime_error("structure.error.funds");
  if (topUp > 0)
    topUpStructuralWork(actor, id, topUp);
  retireConstructionMaterials(work.material, true);
  work.material = none;
  work.supplied = false;
  work.attendance.clear();
  work.blocked.clear();
}
bool World::builderCommitted(Id id) const {
  if (crewContractFor(id) != none)
    return true;
  for (const auto &job : vehicleJobs)
    if (job.worker == id && job.state != VehicleJobState::Complete &&
        job.state != VehicleJobState::Cancelled)
      return true;
  for (const auto &t : constructionTeams)
    if (t.members.contains(id) && t.work != none && live(structuralWorks[t.work]))
      return true;
  for (const auto &p : projects)
    if (p.worker == id && p.state == ProjectState::Working)
      return true;
  for (const auto &p : housingWorks)
    if (p.worker == id && p.state == ProjectState::Working)
      return true;
  for (const auto &p : expansions)
    if (p.worker == id && !p.complete)
      return true;
  for (const auto &p : repairs)
    if (p.worker == id && !p.complete)
      return true;
  return false;
}
Id World::createConstructionTeam(Id actor, Id workshop, Id foreman) {
  const auto &shop = facilities.at(workshop);
  if (!adult(*this, actor) || shop.kind != FacilityKind::Workshop || shop.demolished ||
      (!controls(*this, actor, workshop) && actor != foreman) || !freeWorker(*this, foreman) ||
      (foreman != actor && !residents[foreman].automatic) ||
      residents[foreman].jobSite != workshop || builderCommitted(foreman))
    throw std::runtime_error("structure.error.crew");
  for (const auto &t : constructionTeams)
    if (t.members.contains(foreman))
      throw std::runtime_error("structure.error.crew");
  ConstructionTeam t;
  t.id = Id(constructionTeams.size());
  t.workshop = workshop;
  t.foreman = foreman;
  t.members.insert(foreman);
  constructionTeams.push_back(t);
  return t.id;
}
void World::recruitConstructionWorker(Id actor, Id team, Id worker) {
  auto &t = constructionTeams.at(team);
  if (!adult(*this, actor) || t.foreman == none ||
      (actor != t.foreman && !controls(*this, actor, t.workshop) &&
       !(actor == worker && residents[t.foreman].automatic)) ||
      t.members.size() >= 8 || !freeWorker(*this, worker) || builderCommitted(worker) ||
      residents[worker].jobSite != t.workshop || (worker != actor && !residents[worker].automatic))
    throw std::runtime_error("structure.error.crew");
  for (const auto &other : constructionTeams)
    if (other.members.contains(worker))
      throw std::runtime_error("structure.error.crew");
  t.members.insert(worker);
}
void World::removeConstructionWorker(Id actor, Id team, Id worker) {
  auto &t = constructionTeams.at(team);
  if (!adult(*this, actor) ||
      (actor != t.foreman && actor != worker && !controls(*this, actor, t.workshop)) ||
      !t.members.contains(worker) || residents[worker].carrying != none)
    throw std::runtime_error("structure.error.crew");
  if (t.contract != none)
    crewContracts[t.contract].attendance.erase(worker);
  if (t.work != none) {
    auto &p = structuralWorks[t.work];
    p.attendance.erase(worker);
    if (p.hauler == worker)
      p.hauler = none;
  }
  auto &r = residents[worker];
  if ((r.task == TaskKind::None || r.task == TaskKind::CrewWork) &&
      (r.activity == Activity::Walking || r.activity == Activity::Working)) {
    r.pos = position(worker);
    r.route.clear();
    ++r.routeVersion;
    r.activity = Activity::Idle;
    r.task = TaskKind::None;
    r.target = none;
  }
  t.members.erase(worker);
  if (t.foreman == worker)
    t.foreman = t.members.empty() ? none : *t.members.begin();
  if (t.members.empty() && t.work != none) {
    auto &p = structuralWorks[t.work];
    p.team = none;
    p.hauler = none;
    p.state = StructuralState::Funded;
    p.attendance.clear();
    p.blocked = "structure.error.crew";
    t.work = none;
  }
}
void World::appointForeman(Id actor, Id team, Id worker) {
  auto &t = constructionTeams.at(team);
  if (!adult(*this, actor) || (actor != t.foreman && !controls(*this, actor, t.workshop)) ||
      !t.members.contains(worker) || !freeWorker(*this, worker))
    throw std::runtime_error("structure.error.crew");
  t.foreman = worker;
}
void World::assignStructuralTeam(Id actor, Id id, Id team) {
  auto &p = structuralWorks.at(id);
  auto &t = constructionTeams.at(team);
  if (!adult(*this, actor) ||
      (actor != t.foreman && !controls(*this, actor, t.workshop) && actor != p.actor) ||
      (p.state != StructuralState::Funded && p.state != StructuralState::Working) ||
      p.team != none || t.work != none || t.contract != none || t.foreman == none ||
      t.workshop != p.workshop ||
      (actor != t.foreman && !controls(*this, actor, t.workshop) &&
       !residents[t.foreman].automatic))
    throw std::runtime_error("structure.error.crew");
  for (Id id : t.members)
    if (builderCommitted(id))
      throw std::runtime_error("structure.error.crew");
  t.work = p.id;
  p.team = team;
  if (!p.supplied)
    p.hauler = t.foreman;
  p.state = StructuralState::Working;
  p.workedAt = time;
}
namespace {
std::vector<Vec3> structuralStandingPlaces(const World &w, const StructuralWork &p,
                                           std::size_t count) {
  std::vector<Obstacle> installation;
  if (p.kind == StructuralKind::Partition ||
      (p.kind == StructuralKind::RepairStructure && p.wall != none))
    installation = w.wallSegments(w.interiorWalls[p.wall]);
  else if (p.kind == StructuralKind::CutSlab || p.kind == StructuralKind::FillSlab ||
           p.kind == StructuralKind::RepairStructure) {
    const auto &cut = p.opening;
    float y = p.floor * 3.f;
    installation.push_back({{cut.x0 - .12f, y, cut.z0 - .12f},
                            {cut.x1 + .12f, y + 2.7f, cut.z1 + .12f}});
  }
  auto places = w.constructionStandingPlaces(p.site, count, true, installation);
  if (p.kind == StructuralKind::RepairStructure)
    std::erase_if(places, [&](Vec3 at) { return w.dangerAt(at) > .02f; });
  return places;
}
} // namespace

Vec3 World::structuralDestination(Id worker, Id id) const {
  const auto &p = structuralWorks.at(id);
  if (!p.supplied && p.hauler == worker) {
    if (p.material == none)
      return facilities[p.workshop].pos + Vec3{1.6f, 0, 0};
    if (items[p.material].carrier != worker)
      return items[p.material].pos;
    return p.site;
  }
  if (p.team == none || !constructionTeams[p.team].members.contains(worker))
    throw std::runtime_error("structure.error.crew");
  if (constructionTool(worker) == none)
    return facilities[p.workshop].pos + Vec3{1.6f, 0, 0};
  const auto &members = constructionTeams[p.team].members;
  std::size_t index = std::distance(members.begin(), members.find(worker));
  auto places = structuralStandingPlaces(*this, p, index + 1);
  if (index >= places.size())
    throw std::runtime_error("structure.error.standing_space");
  return places[index];
}
bool World::structuralDecision(Id worker) {
  for (auto &t : constructionTeams)
    if (t.members.contains(worker) && t.work != none) {
      auto &p = structuralWorks[t.work];
      if (!live(p))
        continue;
      if (p.material != none && !usableConstructionMaterials(p.material)) {
        p.blocked = "structure.error.replacement_materials";
        return true;
      }
      Id debris = p.shored() ? structuralDebris(p.id) : none;
      if (!freeWorker(*this, worker, p.material) &&
          (debris == none || !freeWorker(*this, worker, debris)))
        return true;
      try {
        if (debris != none && (items[debris].carrier == worker ||
                              (p.supplied && items[debris].carrier == none && worker == t.foreman))) {
          auto goal = structuralDebrisDestination(worker, p.id);
          if (near(worker, goal, 1.6f))
            clearStructuralDebris(worker, p.id);
          else if (residents[worker].route.empty())
            travel(worker, goal, TaskKind::None, none);
          return true;
        }
        auto goal = structuralDestination(worker, p.id);
        if (near(worker, goal, .7f))
          beginStructuralWork(worker, p.id);
        else
          travel(worker, goal, TaskKind::None, none);
        p.blocked.clear();
      } catch (const std::runtime_error &) {
        p.blocked = "structure.error.route";
      }
      return true;
    }
  return false;
}
void World::beginStructuralWork(Id worker, Id id) {
  auto &p = structuralWorks.at(id);
  auto &r = residents.at(worker);
  if (p.state != StructuralState::Working || p.team == none ||
      !constructionTeams[p.team].members.contains(worker) || !r.alive || !r.present ||
      !freeWorker(*this, worker, p.material) || !onShift(worker) ||
      !near(worker, structuralDestination(worker, id), .8f))
    throw std::runtime_error("structure.error.attend");
  clockOut(worker);
  r.activity = Activity::Working;
}
void World::cancelStructuralWork(Id actor, Id id) {
  auto &p = structuralWorks.at(id);
  if (actor != p.actor || !adult(*this, actor) || !live(p))
    throw std::runtime_error("structure.error.permission");
  if (p.kind == StructuralKind::Transport && p.transport != none && !roads[p.transport].active)
    facilities[roads[p.transport].facility].demolished = true;
  p.state = StructuralState::Cancelled;
  if (p.transport != none)
    for (int f = roads[p.transport].from; f <= roads[p.transport].to; ++f)
      invalidateGeometry(f);
  if (p.material != none) {
    auto &item = items[p.material];
    if (item.carrier != none) {
      auto &r = residents[item.carrier];
      item.pos = position(r.id);
      if (r.carrying == item.id)
        r.carrying = none;
    }
    item.carrier = item.reservedAt = none;
  }
  if (Id debris = structuralDebris(p.id); debris != none && items[debris].carrier != none) {
    auto &item = items[debris];
    auto &carrier = residents[item.carrier];
    item.pos = position(carrier.id);
    carrier.carrying = item.carrier = none;
    if (supportHeight(item.pos, item.pos.y + .03f) < item.pos.y - .05f)
      startItemFall(debris);
  }
  if (p.escrow != none)
    pay(p.escrow, p.payer, accounts[p.escrow].balance, "structural-work-refund");
  if (p.team != none) {
    auto &t = constructionTeams[p.team];
    for (Id worker : t.members) {
      auto &r = residents[worker];
      if ((r.activity == Activity::Working || r.activity == Activity::Walking) &&
          r.task == TaskKind::None) {
        r.activity = Activity::Idle;
        r.pos = position(worker);
        r.route.clear();
        ++r.routeVersion;
      }
    }
    t.work = none;
  }
  p.attendance.clear();
}

void World::structuralTick() {
  for (auto &t : constructionTeams) {
    std::vector<Id> gone;
    for (Id id : t.members)
      if (!adult(*this, id) || residents[id].role != Role::Builder ||
          residents[id].jobSite != t.workshop)
        gone.push_back(id);
    for (Id id : gone) {
      t.members.erase(id);
      if (t.work != none) {
        structuralWorks[t.work].attendance.erase(id);
        if (structuralWorks[t.work].hauler == id)
          structuralWorks[t.work].hauler = none;
      }
    }
    if (!t.members.contains(t.foreman))
      t.foreman = t.members.empty() ? none : *t.members.begin();
    if (t.members.empty() && t.work != none) {
      auto &p = structuralWorks[t.work];
      p.team = none;
      p.state = StructuralState::Funded;
      p.workedAt = -1;
      p.blocked = "structure.error.crew";
      t.work = none;
    }
  }
  for (auto &p : structuralWorks) {
    if (!live(p) || p.state == StructuralState::Proposed)
      continue;
    if (p.material != none && !usableConstructionMaterials(p.material)) {
      p.attendance.clear();
      p.blocked = "structure.error.replacement_materials";
      continue;
    }
    if (p.kind == StructuralKind::RepairStructure) {
      try {
        checkStructuralRecovery(p, p.supplied && (p.shored() || p.wall != none));
      } catch (const std::runtime_error &error) {
        p.attendance.clear();
        p.blocked = error.what();
        continue;
      }
    }
    if (p.team == none) {
      Id candidate = none;
      for (const auto &t : constructionTeams)
        if (t.workshop == p.workshop && t.work == none && t.contract == none && t.foreman != none &&
            residents[t.foreman].automatic &&
            std::any_of(t.members.begin(), t.members.end(), [&](Id worker) {
              return residents[worker].automatic && onShift(worker) && freeWorker(*this, worker);
            }) &&
            std::none_of(t.members.begin(), t.members.end(),
                         [&](Id id) { return builderCommitted(id); })) {
          candidate = t.id;
          break;
        }
      if (candidate == none)
        for (Id worker : facilities[p.workshop].employees)
          if (freeWorker(*this, worker) && residents[worker].automatic && onShift(worker) &&
              !builderCommitted(worker) &&
              std::none_of(constructionTeams.begin(), constructionTeams.end(),
                           [&](const ConstructionTeam &t) { return t.members.contains(worker); })) {
            candidate = createConstructionTeam(worker, p.workshop, worker);
            for (Id helper : facilities[p.workshop].employees)
              if (helper != worker && residents[helper].automatic && freeWorker(*this, helper) &&
                  !builderCommitted(helper) && constructionTeams[candidate].members.size() < 8)
                try {
                  recruitConstructionWorker(worker, candidate, helper);
                } catch (const std::runtime_error &) {
                }
            break;
          }
      if (candidate != none)
        try {
          assignStructuralTeam(constructionTeams[candidate].foreman, p.id, candidate);
        } catch (const std::runtime_error &) {
        }
      if (p.team == none) {
        p.blocked = "structure.error.crew";
        continue;
      }
    }
    auto &t = constructionTeams[p.team];
    if (!p.supplied) {
      p.hauler = scheduledHauler(*this, t, p);
      if (p.hauler == none)
        continue;
      auto &r = residents[p.hauler];
      auto &shop = facilities[p.workshop];
      if (!freeWorker(*this, r.id, p.material) || !onShift(r.id) ||
          r.activity != Activity::Working)
        continue;
      if (p.material == none) {
        if (!near(r.id, shop.pos)) {
          p.blocked = "structure.error.materials";
          continue;
        }
        const auto quote = structuralWorkQuote(p.id);
        Money cost = Money(quote.materials) * 20000;
        if (accounts[p.escrow].balance < cost) {
          p.blocked = "structure.error.funds";
          continue;
        }
        p.material = buyConstructionMaterials(r.id, shop.id, quote.payer, p.escrow, shop.id,
                                              quote.materials, cost, "structural-materials");
        if (p.material == none) {
          p.blocked = "structure.error.materials";
          continue;
        }
        if (p.kind == StructuralKind::RepairStructure)
          items[p.material].quantity = quote.materials;
        p.spent += cost;
      } else {
        if (items[p.material].carrier != r.id && !recoverConstructionMaterials(r.id, p.material))
          continue;
        if (!near(r.id, p.site, .8f) || !unloadConstructionMaterials(r.id, p.material, p.site))
          continue;
        p.supplied = true;
      }
      p.attendance.clear();
      p.blocked.clear();
      continue;
    }
    std::map<Id, double> work;
    double effort = 0;
    bool toolsMissing = false;
    auto places = structuralStandingPlaces(*this, p, t.members.size());
    std::size_t index = 0;
    for (Id worker : t.members) {
      std::size_t slot = index++;
      const auto &r = residents[worker];
      if (constructionTool(worker) == none) {
        double wageReserve = std::ceil(p.remaining / 60) * std::ceil(double(r.hourlyWage) / 60);
        if (freeWorker(*this, worker) && onShift(worker) && r.activity == Activity::Working &&
            accounts[p.escrow].balance >= workshopToolPrice + wageReserve &&
            buyWorkshopTool(worker, p.workshop, p.escrow))
          p.spent += workshopToolPrice;
        else
          toolsMissing = true;
        p.attendance.erase(worker);
        continue;
      }
      if (freeWorker(*this, worker) && onShift(worker) && r.activity == Activity::Working &&
          slot < places.size() && near(worker, places[slot], .8f)) {
        double dt =
            p.attendance.contains(worker) ? std::clamp(time - p.attendance[worker], 0., 60.) : 0;
        p.attendance[worker] = time;
        work[worker] = dt;
        effort += dt;
      } else
        p.attendance.erase(worker);
    }
    if (!effort) {
      p.blocked = toolsMissing                    ? "structure.error.tools"
                  : places.size() < t.members.size() ? "structure.error.standing_space"
                                                    : "structure.error.attend";
      continue;
    }
    bool supervised = work.contains(t.foreman);
    double productivity = supervised ? 1.15 : 1;
    double left = p.remaining;
    if (p.kind == StructuralKind::RepairStructure && p.wall == none && !p.shored())
      left -= p.total * .75;
    double scale = std::min(1., left / (effort * productivity));
    Money wages = 0;
    for (auto [worker, dt] : work)
      wages += Money(std::ceil(dt * scale / 3600 * residents[worker].hourlyWage));
    if (accounts[p.escrow].balance < wages) {
      p.blocked = "structure.error.funds";
      continue;
    }
    for (auto [worker, dt] : work) {
      Money wage = Money(std::ceil(dt * scale / 3600 * residents[worker].hourlyWage));
      pay(p.escrow, residents[worker].account, wage, "structural-crew-wage");
      p.spent += wage;
    }
    if (left < p.remaining && left <= effort * productivity) {
      p.remaining = p.total * .75;
      --items[p.material].quantity;
      p.attendance.clear();
      log("structure.shored", p.actor, p.id);
    } else
      p.remaining = std::max(0., p.remaining - effort * scale * productivity);
    p.blocked.clear();
    if (p.remaining > .001)
      continue;
    try {
      if (p.kind == StructuralKind::Partition) {
        checkPartition(p.wall, p.replacesWall);
        const auto &planned = interiorWalls[p.wall];
        for (const auto &segment : wallSegments(planned))
          checkPlotContents(segment, p.material, true);
        for (const auto &r : residents)
          if (r.alive && r.present && climbing(r.id) &&
              crossesWall(*this, r, planned))
            throw std::runtime_error("structure.error.occupied");
        if (p.replacesWall == none)
          interiorWalls[p.wall].active = true;
        else {
          auto &original = interiorWalls[p.replacesWall];
          original.door = planned.door;
          original.doorWidth = planned.doorWidth;
          original.doorOffset = planned.doorOffset;
        }
      } else if (p.kind == StructuralKind::RemovePartition)
        interiorWalls[p.wall].active = false;
      else if (p.kind == StructuralKind::CutSlab || p.kind == StructuralKind::FillSlab) {
        checkSlabWork(p, true);
        auto &openings = floorPlans[p.floor].openings;
        if (p.kind == StructuralKind::CutSlab)
          openings.push_back(p.opening);
        else
          std::erase(openings, p.opening);
      } else if (p.kind == StructuralKind::RepairStructure) {
        checkStructuralRecovery(p, true);
        if (p.wall == none) {
          auto &level = floorPlans[p.floor];
          auto section = std::find_if(level.slabIntegrity.begin(), level.slabIntegrity.end(),
                                      [&](const auto &entry) {
            return slabSection(entry.first.first, entry.first.second) == p.opening;
          });
          level.slabDebris.erase(section->first);
          level.slabIntegrity.erase(section);
        } else {
          interiorWalls[p.wall].integrity = 1;
          interiorWalls[p.wall].active = true;
        }
      } else if (p.kind == StructuralKind::Transport || p.kind == StructuralKind::RemoveTransport) {
        if (facilities[roads[p.transport].facility].owner != p.payer)
          throw std::runtime_error("structure.error.permission");
        activateRoad(p.transport, p.kind == StructuralKind::Transport);
      } else {
        if (!floorCleared(p.floor, p.id))
          throw std::runtime_error("structure.error.clearance");
        floorPlans[p.floor].deck = p.kind == StructuralKind::RestoreFloor;
        if (!floorPlans[p.floor].deck) {
          floorPlans[p.floor].openings.clear();
          floorPlans[p.floor].slabIntegrity.clear();
          floorPlans[p.floor].slabDebris.clear();
          for (auto &f : facilities)
            if (f.kind == FacilityKind::Elevator)
              std::erase(f.stops, p.floor);
        }
      }
    } catch (const std::runtime_error &e) {
      p.blocked = e.what();
      continue;
    }
    if (p.material != none) {
      items[p.material].consumed = true;
      items[p.material].reservedAt = none;
    }
    pay(p.escrow, operatingAccount(p.workshop), accounts[p.escrow].balance,
        "structural-contractor-profit");
    p.state = StructuralState::Completed;
    p.attendance.clear();
    t.work = none;
    for (Id worker : t.members)
      if (residents[worker].activity == Activity::Working)
        residents[worker].activity = Activity::Idle;
    invalidateGeometry(p.floor);
    if (p.kind == StructuralKind::Partition ||
        (p.kind == StructuralKind::RepairStructure && p.wall != none))
      replanGeometryRoutes(p.floor, wallSegments(interiorWalls[p.replacesWall == none
                                                                   ? p.wall
                                                                   : p.replacesWall]));
    else if (p.kind == StructuralKind::CutSlab) {
      const auto &cut = p.opening;
      float y = p.floor * 3.f;
      replanGeometryRoutes(p.floor, {{{cut.x0, y, cut.z0}, {cut.x1, y + 2.7f, cut.z1}}});
    } else if (p.kind == StructuralKind::RemoveFloor) {
      auto level = layout(p.floor);
      float y = p.floor * 3.f;
      replanGeometryRoutes(p.floor, {{{-level.halfWidth(), y, -level.halfDepth()},
                                      {level.halfWidth(), y + 2.7f, level.halfDepth()}}});
    }
    repriceHousing();
    log("structure.completed", p.actor, p.id);
  }
}

void World::validateStructures() const {
  validateStructuralIntegrity();
  auto ref = [](Id id, std::size_t size) { return id >= 0 && std::size_t(id) < size; };
  for (std::size_t i = 0; i < interiorWalls.size(); ++i) {
    const auto &w = interiorWalls[i];
    if (w.id != Id(i) || !ref(w.owner, accounts.size()) || w.floor < 0 ||
        w.floor >= config.floors || !std::isfinite(w.a.x) || !std::isfinite(w.a.z) ||
        !std::isfinite(w.b.x) || !std::isfinite(w.b.z) || w.a.y != w.floor * 3.f ||
        w.b.y != w.a.y || length(w.b - w.a) < 2.5f || length(w.b - w.a) > 64 || !validDoor(w) ||
        (w.active && !floorPlans[w.floor].deck) || std::abs(w.a.x) >= layout(w.floor).halfWidth() ||
        std::abs(w.b.x) >= layout(w.floor).halfWidth() ||
        std::abs(w.a.z) >= layout(w.floor).halfDepth() ||
        std::abs(w.b.z) >= layout(w.floor).halfDepth())
      throw std::runtime_error("Invalid interior wall");
  }
  std::set<Id> workers;
  for (std::size_t i = 0; i < constructionTeams.size(); ++i) {
    const auto &t = constructionTeams[i];
    if (t.id != Id(i) || !ref(t.workshop, facilities.size()) ||
        facilities[t.workshop].kind != FacilityKind::Workshop || t.members.size() > 8 ||
        (t.members.empty() != (t.foreman == none)) ||
        (t.foreman != none && !t.members.contains(t.foreman)) ||
        (t.work != none &&
         (!ref(t.work, structuralWorks.size()) || structuralWorks[t.work].team != t.id ||
          !live(structuralWorks[t.work]))))
      throw std::runtime_error("Invalid construction team");
    for (Id worker : t.members)
      if (!ref(worker, residents.size()) || !workers.insert(worker).second)
        throw std::runtime_error("Invalid construction member");
  }
  for (std::size_t i = 0; i < structuralWorks.size(); ++i) {
    const auto &p = structuralWorks[i];
    if (p.id != Id(i) || !ref(p.actor, residents.size()) || !ref(p.payer, accounts.size()) ||
        !ref(p.workshop, facilities.size()) ||
        facilities[p.workshop].kind != FacilityKind::Workshop || int(p.kind) < 0 ||
         int(p.kind) > int(StructuralKind::RepairStructure) || int(p.state) < 0 ||
        int(p.state) > int(StructuralState::Cancelled) || p.floor < 0 || p.floor >= config.floors ||
        !std::isfinite(p.total) || p.total <= 0 || !std::isfinite(p.remaining) || p.workedAt < -1 ||
        p.workedAt > time || p.remaining < 0 || p.remaining > p.total ||
        !std::isfinite(p.workedAt) || !std::isfinite(p.site.x) || !std::isfinite(p.site.y) ||
        !std::isfinite(p.site.z) || p.budget <= 0 || p.spent < 0 || p.spent > p.budget ||
        (p.escrow != none && !ref(p.escrow, accounts.size())) ||
        (p.state != StructuralState::Proposed && p.state != StructuralState::Cancelled &&
         p.escrow == none) ||
        (p.team != none && !ref(p.team, constructionTeams.size())) ||
        (p.state == StructuralState::Working &&
         (p.team == none || constructionTeams[p.team].work != p.id)) ||
        ((p.state == StructuralState::Proposed || p.state == StructuralState::Funded) &&
         p.team != none) ||
         (p.wall != none && !ref(p.wall, interiorWalls.size())) ||
         (p.replacesWall != none &&
          (p.kind != StructuralKind::Partition || !ref(p.replacesWall, interiorWalls.size()) ||
           p.wall == none || p.replacesWall == p.wall ||
           interiorWalls[p.replacesWall].floor != p.floor)) ||
        (p.transport != none && !ref(p.transport, roads.size())) ||
        ((p.kind == StructuralKind::Transport || p.kind == StructuralKind::RemoveTransport) &&
         p.transport == none) ||
        ((p.kind == StructuralKind::Partition || p.kind == StructuralKind::RemovePartition) &&
         p.wall == none) ||
        (p.material != none && !ref(p.material, items.size())) ||
        (p.hauler != none && !ref(p.hauler, residents.size())) || p.blocked.size() > 128)
      throw std::runtime_error("Invalid structural contract");
    if (p.kind == StructuralKind::RepairStructure &&
        ((p.wall != none && interiorWalls[p.wall].floor != p.floor) ||
         (p.material != none && (items[p.material].quantity < 1 || items[p.material].quantity > 4)) ||
         (p.wall == none && (p.floor == 0 || !std::isfinite(p.opening.x0) ||
          !std::isfinite(p.opening.z0) || p.opening.x1 - p.opening.x0 != 8 ||
          p.opening.z1 - p.opening.z0 != 8 || std::fmod(p.opening.x0, 8.f) != 0 ||
          std::fmod(p.opening.z0, 8.f) != 0))))
      throw std::runtime_error("Invalid structural recovery");
    for (auto [worker, at] : p.attendance)
      if (!ref(worker, residents.size()) || p.team == none ||
          !constructionTeams[p.team].members.contains(worker) || !std::isfinite(at) || at < 0 ||
          at > time)
        throw std::runtime_error("Invalid construction attendance");
  }
  if (!floorPlans.empty() && !floorPlans[0].deck)
    throw std::runtime_error("Missing entrance slab");
  validateSlabOpenings();
  for (const auto &h : housing)
    if (h.active && h.floor >= 0 && std::size_t(h.floor) < floorPlans.size() &&
        !floorPlans[h.floor].deck)
      throw std::runtime_error("Home on a removed floor");
  for (const auto &f : facilities)
    if (!f.demolished && f.floor >= 0 && std::size_t(f.floor) < floorPlans.size() &&
        !floorPlans[f.floor].deck)
      throw std::runtime_error("Facility on a removed floor");
}
} // namespace mega
