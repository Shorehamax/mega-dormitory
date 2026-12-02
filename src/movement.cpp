#include "mega/world.hpp"
#include <limits>
#include <numeric>
namespace mega {
static std::uint64_t obstacleKey(int floor, int x, int z) {
  return (std::uint64_t(floor) << 26) | (std::uint64_t(x + 4096) << 13) | std::uint64_t(z + 4096);
}
float World::walkingSpeed(Id id, bool running) const {
  const auto &r = residents.at(id);
  float training = std::clamp(r.fitness, 0.f, 100.f) / 100.f;
  float condition = std::clamp(r.health / 50.f, .45f, 1.f);
  bool sprint = running && r.energy > .12f && r.thirst < 1.1f;
  return (sprint ? 7.2f : 3.6f) * (1 + training * .25f) * condition;
}
void World::exercise(Id id, double seconds, float intensity) {
  auto &r = residents.at(id);
  if (!r.alive || !r.present || !std::isfinite(seconds) || seconds <= 0 ||
      !std::isfinite(intensity) || intensity <= 0)
    return;
  float hours = float(std::min(seconds, 3600.0) / 3600.0), effort = std::clamp(intensity, 0.f, 3.f);
  if (r.energy > .15f && r.hunger < .95f && r.thirst < .95f && r.health > 25) {
    r.fitness = std::clamp(r.fitness + hours * effort * 1.5f * (1 - r.fitness / 100.f), 0.f, 100.f);
    r.strength =
        std::min(100.f, r.strength + hours * effort * .8f * std::max(0.f, 1 - r.strength / 100.f));
  }
  r.energy = std::max(0.f, r.energy - hours * effort * .035f);
  r.thirst = std::min(1.4f, r.thirst + hours * effort * .025f);
  r.hunger = std::min(1.4f, r.hunger + hours * effort * .015f);
}
Vec3 World::coarsePosition(Id id) const {
  const auto &r = residents.at(id);
  if (r.route.empty())
    return r.pos;
  if (time <= r.route.front().time)
    return r.route.front().p;
  for (std::size_t i = 1; i < r.route.size(); ++i)
    if (time < r.route[i].time) {
      auto &a = r.route[i - 1];
      auto &b = r.route[i];
      return a.p + (b.p - a.p) * float((time - a.time) / (b.time - a.time));
    }
  return r.route.back().p;
}
Vec3 World::position(Id id) const {
  const auto &r = residents.at(id);
  if (r.lift != none)
    return liftPassengerPosition(id);
  if (r.ambulance != none)
    return ambulancePosition(r.ambulance);
  if (r.carriedBy != none)
    return position(r.carriedBy) + Vec3{0, .7f, .8f};
  auto it = crowd.find(id);
  return it == crowd.end() ? coarsePosition(id) : it->second.pos;
}
const std::vector<Obstacle> &World::floorObstacles(int floor) const {
  auto it = obstacles.find(floor);
  if (it != obstacles.end())
    return it->second;
  auto &out = obstacles[floor];
  auto l = layout(floor);
  if (!l.deck)
    return out;
  float y = floor * 3.f;
  auto add = [&](Vec3 p, Vec3 size) { out.push_back({p - size * .5f, p + size * .5f}); };
  auto homes = floorHomes.find(floor);
  if (homes != floorHomes.end()) {
    std::set<int> bunks;
    for (Id id : homes->second) {
      const auto &h = housing[id];
      if (!h.active)
        continue;
      auto p = homePosition(id);
      if (h.custom) {
        add(p + Vec3{0, .55f, 0}, {1.18f, 1.1f, 2.5f});
        continue;
      }
      int base = h.bed % l.tierSize();
      if (!bunks.insert(base).second)
        continue;
      add(p + Vec3{0, 1.4f, 0}, {1.18f, 2.8f, 2.5f});
      if ((base / l.banks() + floor) % 3 == 0)
        add(p + Vec3{1.2f, .6f, .4f}, {.6f, 1.2f, .7f});
    }
  }
  if (floor > 0)
    for (int side : {-1, 1}) {
      bool door = side == 1 && std::any_of(lifts.begin(), lifts.end(), [&](const LiftCar &c) {
                    const auto &stops = facilities[c.facility].stops;
                    return std::find(stops.begin(), stops.end(), floor) != stops.end();
                  });
      for (auto [start, end] : l.shaftRailSpans(side, door))
        add({side * (l.shaftWidth() + .05f), y + .52f, (start + end) * .5f},
            {.12f, 1.04f, end - start});
    }
  auto fit = floorFacilities.find(floor);
  if (fit != floorFacilities.end())
    for (Id id : fit->second) {
      auto &f = facilities[id];
      if (!f.demolished) {
        auto fixtures = facilityFixtures(f);
        out.insert(out.end(), fixtures.begin(), fixtures.end());
      }
    }
  for (int side : {-1, 1}) {
    add({side * 10.f, y + .4f, 7.5f}, {1.7f, .8f, 1.2f});
    add({side * 10.f, y + .5f, 9}, {.7f, 1, .7f});
  }
  if (floor == 0 && config.layoutVersion > 1) {
    float z = l.halfDepth() - 46;
    for (int side : {-1, 1})
      for (int row = 0; row < 3; ++row)
        add({side * 6.f, .4f, z - row * 3}, {3, .8f, .7f});
  }
  for (const auto &road : roads)
    if (!road.active && floor >= road.from && floor <= road.to &&
        std::any_of(structuralWorks.begin(), structuralWorks.end(), [&](const StructuralWork &p) {
          return p.kind == StructuralKind::Transport && p.transport == road.id &&
                 (p.state == StructuralState::Funded || p.state == StructuralState::Working);
        })) {
      float z = road.kind == RoadKind::Ramp ? road.pos.z + road.length / 2 : road.pos.z;
      add({road.pos.x, floor * 3.f + 1, z}, {road.width + .3f, 2, road.length + .3f});
    }
  for (const auto &road : roads)
    if (road.active && floor >= road.from && floor <= road.to) {
      if (road.kind == RoadKind::Ramp) {
        for (float z = 0; z < road.length; z += 1)
          for (int side : {-1, 1}) {
            Vec3 p =
                road.pos + Vec3{side * (road.width / 2 + .1f), z / road.length * 3 + .55f, z + .5f};
            add(p, {.12f, 1.1f, 1.05f});
          }
      } else {
        float y = floor * 3.f;
        for (int side : {-1, 1})
          add({road.pos.x + side * (road.width / 2 + .1f), y + .6f, road.pos.z},
              {.15f, 1.2f, road.length});
        if (freightGateClosed(road.id, floor))
          for (int side : {-1, 1})
            add({road.pos.x, y + .65f, road.pos.z + side * (road.length / 2 + .1f)},
                {road.width, 1.3f, .15f});
      }
    }
  if (l.deck)
    for (const auto &wall : interiorWalls)
      if (wall.floor == floor && wall.active) {
        auto segments = wallSegments(wall);
        out.insert(out.end(), segments.begin(), segments.end());
      }
  for (const auto &o : out)
    for (int z = int(std::floor(o.min.z - .4f)); z <= int(std::floor(o.max.z + .4f)); ++z)
      for (int x = int(std::floor(o.min.x - .4f)); x <= int(std::floor(o.max.x + .4f)); ++x)
        obstacleCells[obstacleKey(floor, x, z)].push_back(o);
  return out;
}
bool World::clearPosition(Vec3 p, float radius) const {
  int f = std::clamp(int(std::floor((p.y + .05f) / 3)), 0, config.floors - 1);
  auto l = layout(f);
  if (std::abs(p.x) > l.halfWidth() - radius || std::abs(p.z) > l.halfDepth() - radius)
    return false;
  if (!l.supported(p))
    return false;
  if (std::size_t(f) < floorPlans.size())
    for (const auto &cut : floorPlans[f].openings)
      if (obstacleClearance(p, {{cut.x0, p.y, cut.z0}, {cut.x1, p.y + 1, cut.z1}}) < radius)
        return false;
  for (const auto &cut : l.failures)
    if (obstacleClearance(p, {{cut.x0, p.y, cut.z0}, {cut.x1, p.y + 1, cut.z1}}) < radius)
      return false;
  (void)floorObstacles(f);
  if (radius <= .4f) {
    auto it = obstacleCells.find(obstacleKey(f, int(std::floor(p.x)), int(std::floor(p.z))));
    if (it != obstacleCells.end())
      for (const auto &o : it->second)
        if (overlaps(p, o, radius))
          return false;
  } else
    for (const auto &o : floorObstacles(f))
      if (overlaps(p, o, radius))
        return false;
  return true;
}
Vec3 World::accessible(Vec3 p) const {
  if (clearPosition(p))
    return p;
  for (float distance = .4f; distance < 5; distance += .4f)
    for (int a = 0; a < 16; ++a) {
      Vec3 q = p + Vec3{std::sin(a * .392699f) * distance, 0, std::cos(a * .392699f) * distance};
      if (clearPosition(q))
        return q;
    }
  throw std::runtime_error("Destination has no accessible standing space");
}
std::vector<Vec3> World::floorPath(Vec3 from, Vec3 to, bool avoidHazards, Id vehicle) const {
  int floor = std::clamp(int(std::round(to.y / 3)), 0, config.floors - 1);
  from = accessible(from);
  to = accessible(to);
  float allowedDanger = avoidHazards ? dangerAt(from) + .025f : 10.f;
  bool scoreDanger = avoidHazards && (!activeFires.empty() || !floorPlans[floor].slabIntegrity.empty());
  std::vector<Vec3> trafficPeople;
  float trafficRadius = 0;
  std::vector<Obstacle> workOpenings;
  if (vehicle != none) {
    trafficRadius = std::hypot(vehicleWidth(vehicle) / 2, vehicleLength(vehicle) / 2) + .45f;
    for (const auto &r : residents)
      if (r.id != vehicles[vehicle].driver && r.alive && r.present && r.vehicle == none &&
          r.lift == none && r.ambulance == none && r.carriedBy == none) {
        auto p = position(r.id);
        if (std::abs(p.y - to.y) < 1.6f && std::hypot(p.x - from.x, p.z - from.z) > trafficRadius)
          trafficPeople.push_back(p);
      }
    for (const auto &cut : floorPlans[floor].openings)
      workOpenings.push_back({{cut.x0, to.y, cut.z0}, {cut.x1, to.y + 2.7f, cut.z1}});
  }
  auto safe = [&](Vec3 p) {
    if (!clearPosition(p) || (avoidHazards && dangerAt(p) > allowedDanger))
      return false;
    if (vehicle != none)
      for (auto person : trafficPeople) {
        float dx = person.x - p.x, dz = person.z - p.z;
        if (dx * dx + dz * dz < trafficRadius * trafficRadius)
          return false;
      }
    if (vehicle != none)
      for (float yaw : {0.f, .7853982f, 1.5707963f, 2.3561945f}) {
        if (!vehicleFits(vehicle, p, yaw, false))
          return false;
        if (!workOpenings.empty()) {
          auto footprint = orientedObstacle(p, {vehicleWidth(vehicle), 1.8f, vehicleLength(vehicle)},
                                            yaw);
          for (const auto &hole : workOpenings)
            if (obstacleSeparation(footprint, hole) < .1f)
              return false;
        }
      }
    return true;
  };
  auto clearLine = [&](Vec3 a, Vec3 b) {
    int steps = std::max(1, int(std::ceil(length(b - a) / .35f)));
    for (int i = 0; i <= steps; ++i)
      if (!safe(a + (b - a) * (float(i) / steps)))
        return false;
    return true;
  };
  if (clearLine(from, to))
    return {from, to};
  auto l = layout(floor);
  // Coarse search is cheap in open corridors; quarter-metre fallback resolves
  // the 0.9 m gaps between bunks without shrinking residents' collision bodies.
  auto search = [&](float step, float margin) -> std::vector<Vec3> {
    int x0 = int(std::ceil(std::max(-l.halfWidth() + .4f, std::min(from.x, to.x) - margin) / step));
    int x1 = int(std::floor(std::min(l.halfWidth() - .4f, std::max(from.x, to.x) + margin) / step));
    int z0 = int(std::ceil(std::max(-l.halfDepth() + .4f, std::min(from.z, to.z) - margin) / step));
    int z1 = int(std::floor(std::min(l.halfDepth() - .4f, std::max(from.z, to.z) + margin) / step));
    int width = x1 - x0 + 1, depth = z1 - z0 + 1;
    if (width <= 0 || depth <= 0)
      return {};
    int n = width * depth;
    std::vector<signed char> free(n, -1);
    auto point = [&](int i) {
      return Vec3{(i % width + x0) * step, to.y, (i / width + z0) * step};
    };
    auto walkable = [&](int i) {
      if (free[i] < 0)
        free[i] = safe(point(i));
      return free[i] == 1;
    };
    auto closest = [&](Vec3 p) {
      int best = -1;
      float score = 1e20f;
      int px = int(std::round(p.x / step)), pz = int(std::round(p.z / step));
      int radius = int(std::ceil(2 / step));
      for (int z = std::max(z0, pz - radius); z <= std::min(z1, pz + radius); ++z)
        for (int x = std::max(x0, px - radius); x <= std::min(x1, px + radius); ++x) {
          int i = (z - z0) * width + x - x0;
          float d = length(point(i) - p);
          if (d < score && walkable(i) && clearLine(p, point(i))) {
            best = i;
            score = d;
          }
        }
      return best;
    };
    int start = closest(from), end = closest(to);
    if (start < 0 || end < 0)
      return {};
    std::vector<float> cost(n, 1e20f);
    std::vector<int> parent(n, -1);
    std::vector<bool> closed(n);
    using Node = std::pair<float, int>;
    std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open;
    cost[start] = 0;
    open.push({length(point(start) - point(end)), start});
    while (!open.empty()) {
      int i = open.top().second;
      open.pop();
      if (closed[i])
        continue;
      closed[i] = true;
      if (i == end)
        break;
      for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx) {
          if (!dx && !dz)
            continue;
          int x = i % width + dx, z = i / width + dz;
          if (x < 0 || z < 0 || x >= width || z >= depth)
            continue;
          int j = z * width + x;
          if (closed[j] || !walkable(j))
            continue;
          if (dx && dz && (!walkable(i + dx) || !walkable(i + dz * width)))
            continue;
          float risk = scoreDanger ? dangerAt(point(j)) : 0.f;
          float c = cost[i] + step * (dx && dz ? 1.414214f : 1.f) * (1 + risk * 12);
          if (c >= cost[j] || !clearLine(point(i), point(j)))
            continue;
          cost[j] = c;
          parent[j] = i;
          open.push({c + length(point(j) - point(end)), j});
        }
    }
    if (start != end && parent[end] < 0)
      return {};
    std::vector<Vec3> reverse;
    for (int i = end; i != start; i = parent[i])
      reverse.push_back(point(i));
    reverse.push_back(point(start));
    std::vector<Vec3> result{from};
    for (auto it = reverse.rbegin(); it != reverse.rend(); ++it)
      result.push_back(*it);
    result.push_back(to);
    for (std::size_t i = 1; i + 1 < result.size();) {
      if (length(cross(result[i] - result[i - 1], result[i + 1] - result[i])) < .001f &&
          clearLine(result[i - 1], result[i + 1]))
        result.erase(result.begin() + i);
      else
        ++i;
    }
    return result;
  };
  for (auto [step, margin] : {std::pair{1.f, 24.f}, std::pair{.25f, 24.f}, std::pair{.25f, 64.f}}) {
    auto path = search(step, margin);
    if (!path.empty())
      return path;
  }
  throw std::runtime_error("No navigable route to this destination");
}

std::vector<Waypoint> World::walkingRoute(Id id, Vec3 p, Vec3 dest) const {
  const auto &r = residents.at(id);
  std::vector<Waypoint> planned{{p, time}};
  double at = time;
  auto point = [&](Vec3 next) {
    float distance = length(next - p);
    if (distance < .001f)
      return;
    double speed =
        (std::abs(next.y - p.y) > .1f ? 3.0 : walkingSpeed(id)) / (1440 / config.dayMinutes);
    at += distance / speed;
    planned.push_back({next, at});
    p = next;
  };
  if (auto found = bodyPlatforms.find(id);
      found != bodyPlatforms.end() && length(p - position(id)) < .01f) {
    const auto &contact = found->second;
    Vec3 exit;
    if (contact.freight) {
      const auto &road = roads[contact.id];
      if (road.moving || (std::abs(p.y - road.from * 3.f) > .03f &&
                          std::abs(p.y - road.to * 3.f) > .03f))
        throw std::runtime_error("structure.error.route");
      float end = road.length / 2 + .65f;
      exit = {p.x, p.y, road.pos.z + (p.z < road.pos.z ? -end : end)};
    } else {
      if (contact.offset != 0 || !liftDoorsOpen(contact.id))
        throw std::runtime_error("structure.error.route");
      exit = liftDoor(int(std::round(p.y / 3)));
    }
    if (!clearPosition(exit) || length(moveCapsule(id, p, exit - p, false, true) - exit) > .04f)
      throw std::runtime_error("structure.error.route");
    point(exit);
  }
  auto path = [&](Vec3 target) {
    auto path =
        floorPath(p, target,
                  activeFires.empty() || (r.role != Role::Firefighter && extinguisher(id) == none));
    for (auto q : path)
      point(q);
  };
  if (std::abs(p.y - dest.y) > .1f) {
    int ladder =
        config.layoutVersion == 1 ? 0 : (p.z + dest.z >= 0 ? 0 : 2) + (dest.y < p.y ? 1 : 0);
    auto l = layout();
    auto served = [&](int candidate) {
      auto from = l.landing(candidate, p.y), to = l.landing(candidate, dest.y);
      return layout(int(std::round(from.y / 3))).supported(from) &&
             layout(int(std::round(to.y / 3))).supported(to);
    };
    if (!served(ladder)) {
      int alternate = 0;
      while (alternate < l.ladderCount() && !served(alternate))
        ++alternate;
      if (alternate == l.ladderCount())
        throw std::runtime_error("structure.error.route");
      ladder = alternate;
    }
    path(l.landing(ladder, p.y));
    point(l.ladder(ladder, p.y));
    point(l.ladder(ladder, dest.y));
    point(l.landing(ladder, dest.y));
  }
  path(dest);
  return planned;
}

void World::routeTo(Id id, Vec3 dest) {
  auto &r = residents.at(id);
  auto planned = walkingRoute(id, position(id), dest);
  if (auto found = bodyPlatforms.find(id); found != bodyPlatforms.end()) {
    auto contact = found->second;
    double &doors = contact.freight ? roads[contact.id].doorsUntil : lifts[contact.id].doorsUntil;
    if (planned.size() > 1)
      doors = std::max(doors, planned[1].time + 60);
  }
  r.pos = planned.front().p;
  r.route = std::move(planned);
  ++r.routeVersion;
  if (auto it = crowd.find(id); it != crowd.end()) {
    it->second.version = r.routeVersion;
    it->second.next = 1;
  }
}
bool World::routeCrossesGeometry(const Resident &r, int floor,
                                const std::vector<Obstacle> &plots) const {
  if (r.route.size() < 2)
    return false;
  float y = floor * 3.f;
  std::size_t next = 1;
  if (auto body = crowd.find(r.id); body != crowd.end() && body->second.version == r.routeVersion)
    next = std::max(next, body->second.next);
  else
    while (next < r.route.size() && r.route[next].time < time)
      ++next;
  Vec3 from = position(r.id);
  for (; next < r.route.size(); ++next) {
    Vec3 to = r.route[next].p;
    if (std::abs(from.y - y) <= .1f && std::abs(to.y - y) <= .1f)
      for (const auto &plot : plots)
        if (plot.min.y < y + 1.75f && plot.max.y > y &&
            segmentHitsObstacle(from + Vec3{0, .8f, 0}, to + Vec3{0, .8f, 0}, plot, .3f))
          return true;
    from = to;
  }
  return false;
}
void World::replanGeometryRoutes(int floor, const std::vector<Obstacle> &plots, Id removedRoad) {
  for (auto &r : residents) {
    if (!r.alive || !r.present || r.lift != none || r.ambulance != none || r.vehicle != none ||
        r.carriedBy != none || r.ladder >= 0 || looseBodies.contains(r.id) || climbing(r.id) ||
        !routeCrossesGeometry(r, floor, plots))
      continue;
    const Vec3 goal = r.route.back().p;
    try {
      const Vec3 actual = position(r.id);
      if (!clearPosition(goal) ||
          (std::abs(actual.y - floor * 3.f) <= .1f && !layout(floor).supported(actual)))
        throw std::runtime_error("structure.error.route");
      routeTo(r.id, goal);
      double at = r.route.back().time;
      if (r.queuedAt != none) {
        auto &f = facilities[r.queuedAt];
        for (auto &s : f.serving)
          if (s.resident == r.id) {
            double duration = f.kind == FacilityKind::School ? std::max(1800., f.duration)
                                                            : f.duration;
            if (s.until >= 0) {
              s.until = at + duration;
              schedule(s.until, EventKind::FinishService, f.id, r.id);
            } else
              s.remaining = std::max(s.remaining, at - time + duration);
          }
      } else {
        schedule(std::max(time + .01, at), EventKind::Arrive, r.id, none, r.routeVersion);
      }
    } catch (const std::runtime_error &) {
      Id service = r.queuedAt;
      // A suspended lift call must not keep a resident whose approach no longer exists.
      if (liftJourneys.contains(r.id))
        cancelLift(r.id);
      if (service != none)
        leaveQueue(r.id);
      if (r.activity != Activity::Escorted)
        stopWalking(r.id);
      else {
        r.pos = position(r.id);
        r.route.clear();
        ++r.routeVersion;
      }
      if (r.automatic) {
        recordPlanChange(r.id, PlanChange::Unreachable, service);
        schedule(time + 1, EventKind::Decide, r.id, none, 1);
      }
    }
  }
  for (auto &[id, journey] : vehicleJourneys) {
    auto &vehicle = vehicles[id];
    if (vehicle.road != none || vehicle.freightLift != none || vehicle.airborne)
      continue;
    Vec3 from = vehicle.pos;
    bool crosses = false;
    float y = floor * 3.f, margin = vehicleWidth(id) / 2;
    for (std::size_t i = journey.next; i < journey.path.size() && !crosses; ++i) {
      Vec3 to = journey.path[i].pos;
      if (removedRoad != none && journey.path[i].link == removedRoad) {
        crosses = true;
        break;
      }
      if (std::abs(from.y - y) < .15f && std::abs(to.y - y) < .15f)
        for (const auto &plot : plots)
          if (plot.min.y < y + 1.75f && plot.max.y > y &&
              segmentHitsObstacle(from + Vec3{0, .8f, 0}, to + Vec3{0, .8f, 0}, plot, margin)) {
            crosses = true;
            break;
          }
      from = to;
    }
    if (!crosses)
      continue;
    vehicle.speed = 0;
    for (auto &road : roads)
      std::erase_if(road.calls, [&](const VehicleLiftCall &call) { return call.vehicle == id; });
    try {
      journey.path = planVehicleRoute(journey.driver, id, journey.goal);
      journey.next = 0;
      journey.blockedAt = journey.recoveryUntil = -1;
      journey.reversing = false;
    } catch (const std::runtime_error &) {
      journey.path.clear();
      journey.next = 0;
      journey.autoExit = false;
    }
  }
}
void World::focus(int floor) {
  if (focusFloor != floor)
    crowdGrid.clear();
  focusFloor = floor;
  nearbyResidents.clear();
  for (auto &r : residents) {
    Vec3 p = position(r.id);
    if (r.alive && r.present && std::abs(p.y - floor * 3.f) < 6 &&
        r.activity != Activity::Sleeping && r.vehicle == none && r.ambulance == none &&
        r.carriedBy == none && r.lift == none) {
      nearbyResidents.push_back(r.id);
      if (!crowd.contains(r.id)) {
        std::size_t next = 1;
        while (next < r.route.size() && r.route[next].time < time)
          ++next;
        crowd.emplace(r.id, CrowdBody{p, r.routeVersion, next});
      }
    } else if (auto it = crowd.find(r.id); it != crowd.end()) {
      // Preserve delayed movement when changing simulation detail level.
      Vec3 actual = it->second.pos;
      auto next = it->second.next;
      crowd.erase(it);
      if (!r.route.empty() && next < r.route.size()) {
        std::vector<Waypoint> route{{actual, time}};
        double at = time;
        Vec3 p = actual;
        for (std::size_t i = next; i < r.route.size(); ++i) {
          at += length(r.route[i].p - p) / walkingSpeed(r.id) * (1440 / config.dayMinutes);
          p = r.route[i].p;
          route.push_back({p, at});
        }
        r.route = std::move(route);
      } else
        r.pos = actual;
    }
  }
}
Vec3 World::moveCapsule(Id id, Vec3 p, Vec3 delta, bool people, bool deckContact) const {
  (void)residents.at(id);
  constexpr float height = 1.75f;
  int steps = std::max(1, int(std::ceil(length(delta) / .12f)));
  Vec3 step = delta * (1.f / steps);
  bool offCamera = people && (crowdGrid.empty() || focusFloor < 0 ||
                             std::abs(p.y - focusFloor * 3.f) + std::abs(delta.y) >= 4.f);
  std::vector<Id> nearby;
  if (offCamera)
    for (const auto &other : residents)
      if (other.id != id && other.alive && other.present) {
        auto at = position(other.id);
        if (std::abs(at.x - p.x) < std::abs(delta.x) + .6f &&
            std::abs(at.y - p.y) < std::abs(delta.y) + 1.75f &&
            std::abs(at.z - p.z) < std::abs(delta.z) + .6f)
          nearby.push_back(other.id);
      }
  auto hits = [&](Vec3 q, const Obstacle &o) {
    if (!overlaps(q, o))
      return false;
    if (!overlaps(p, o))
      return true;
    if (q.y == p.y)
      return obstacleClearance(q, o) <= obstacleClearance(p, o) + .000001f;
    // A loaded or displaced capsule may already intersect a fixture.
    // Vertical motion is allowed only toward the nearest free side.
    auto depth = [&](Vec3 at) { return std::min(at.y + height - o.min.y, o.max.y - at.y); };
    return depth(q) >= depth(p) - .000001f;
  };
  auto hitsPerson = [&](Vec3 q, Id other) {
    const auto &o = residents[other];
    if (other == id || !o.alive || !o.present || o.activity == Activity::Sleeping ||
        o.vehicle != none || o.ambulance != none || o.carriedBy != none)
      return false;
    auto at = position(other);
    Vec3 d = q - at;
    if (std::abs(d.y) >= 1.7f || d.x * d.x + d.z * d.z >= .58f * .58f)
      return false;
    Vec3 prior = p - at;
    // Coarse routes or a loaded world can begin in contact. Only allow separation.
    return std::abs(prior.y) >= 1.7f || prior.x * prior.x + prior.z * prior.z >= .58f * .58f ||
           dot(d, d) <= dot(prior, prior) + .000001f;
  };
  auto blocked = [&](Vec3 q) {
    if (deckContact) {
      // Check the same slab rectangles as the renderer, including opening edges.
      int floor = int(std::floor((q.y + height + Layout::slabThickness) / 3));
      float top = floor * 3.f;
      if (floor >= 0 && floor < config.floors && q.y < top &&
          q.y + height > top - Layout::slabThickness) {
        // The vertical capsule overlaps the landing lip slightly before its
        // feet reach the top of a ramp. The slope supports that transition.
        bool rampJoint = q.y >= top - .18f && std::any_of(roads.begin(), roads.end(),
            [&](const RoadLink &r) {
              return r.active && r.kind == RoadKind::Ramp && r.to == floor &&
                     std::abs(q.x - r.pos.x) < r.width / 2 &&
                     std::abs(q.z - (r.pos.z + r.length)) < .3f;
            });
        if (!rampJoint)
          for (const auto &slab : layout(floor).slabs(floor))
            if (hits(q, {slab.center - slab.size * .5f, slab.center + slab.size * .5f}))
              return true;
      }
    }
    int first = std::max(0, int(std::floor(q.y / 3)));
    int last = std::min(config.floors - 1, int(std::floor((q.y + height) / 3)));
    for (int floor = first; floor <= last; ++floor) {
      (void)floorObstacles(floor);
      auto cell = obstacleCells.find(obstacleKey(floor, int(std::floor(q.x)), int(std::floor(q.z))));
      if (cell != obstacleCells.end())
        for (const auto &obstacle : cell->second)
          if (hits(q, obstacle))
            return true;
      if (std::abs(q.z) < 1.9f && std::abs(q.x - liftHalfWidth() - .3f) < .5f)
        if (auto gate = liftLandingGate(floor); gate && hits(q, *gate))
          return true;
    }
    if (std::abs(q.z) < 1.95f && std::abs(q.x) < 8.5f) {
      float half = liftHalfWidth();
      auto cabinPart = [&](Vec3 center, Vec3 size) {
        return hits(q, {center - size * .5f, center + size * .5f});
      };
      for (const auto &lift : lifts) {
        float y = liftHeight(lift.id);
        if (q.y + height <= y - LiftCar::deckThickness || q.y >= y + LiftCar::roofHeight)
          continue;
        if (cabinPart({0, y - LiftCar::deckThickness / 2, 0},
                      {half * 2, LiftCar::deckThickness, LiftCar::halfDepth * 2}) ||
            cabinPart({0, y + LiftCar::roofHeight - .07f, 0},
                      {half * 2, .14f, LiftCar::halfDepth * 2}) ||
            cabinPart({-half, y + 1.25f, 0}, {.12f, 2.5f, 3.f}))
          return true;
        for (int side : {-1, 1})
          if (cabinPart({0, y + 1.25f, side * 1.5f}, {half * 2, 2.5f, .12f}))
            return true;
        if (q.x > half - .5f) {
          if (liftDoorsOpen(lift.id)) {
            if (cabinPart({half + 1.2f, y - .04f, 0}, {2.4f, .08f, 2.7f}))
              return true;
          } else if (cabinPart({half, y + 1.25f, 0}, {.1f, 2.5f, 3.f}))
            return true;
        }
      }
    }
    for (const auto &road : roads)
      if (road.active && road.kind == RoadKind::FreightLift &&
          std::abs(q.x - road.pos.x) < road.width / 2 + .4f &&
          std::abs(q.z - road.pos.z) < road.length / 2 + .4f) {
        float y = freightHeight(road.id);
        Vec3 half{road.width / 2, .12f, road.length / 2};
        Vec3 center{road.pos.x, y - .12f, road.pos.z};
        if (hits(q, {center - half, center + half}))
          return true;
        // The guard rails travel with the deck between the fixed landing rails.
        if (road.moving)
          for (int side : {-1, 1}) {
            Vec3 rail{road.pos.x + side * half.x, y + .5f, road.pos.z};
            Vec3 extent{.06f, .5f, half.z};
            if (hits(q, {rail - extent, rail + extent}))
              return true;
          }
      }
    for (const auto &v : vehicles)
      if (v.driver != id && q.y < v.pos.y + 1.6f && q.y + height > v.pos.y &&
          std::abs(q.x - v.pos.x) < 4 && std::abs(q.z - v.pos.z) < 4 &&
          hits(q, orientedObstacle(v.pos + Vec3{0, .8f, 0},
                                   {vehicleWidth(v.id), 1.6f, vehicleLength(v.id)}, v.yaw)))
        return true;
    if (offCamera)
      return std::any_of(nearby.begin(), nearby.end(), [&](Id other) { return hitsPerson(q, other); });
    if (people) {
      for (int y = int(std::floor(q.y / 3)) - 1; y <= int(std::floor(q.y / 3)) + 1; ++y)
        for (int z = int(std::floor(q.z)) - 1; z <= int(std::floor(q.z)) + 1; ++z)
          for (int x = int(std::floor(q.x)) - 1; x <= int(std::floor(q.x)) + 1; ++x) {
            auto it = crowdGrid.find({x, y, z});
            if (it == crowdGrid.end())
              continue;
             for (Id other : it->second)
               if (hitsPerson(q, other))
                 return true;
           }
      if (std::abs(q.z) < 4 && std::abs(q.x) < 12)
        for (const auto &lift : lifts)
          if (std::abs(q.y - liftHeight(lift.id)) < 1.75f)
            for (const auto &passenger : lift.passengers)
              if (hitsPerson(q, passenger.resident))
                return true;
    }
    return false;
  };
  for (int i = 0; i < steps; ++i)
    for (auto axis : {Vec3{step.x, 0, 0}, Vec3{0, 0, step.z}, Vec3{0, step.y, 0}}) {
      float distance = std::abs(axis.x + axis.y + axis.z);
      if (distance == 0)
        continue;
      if (!blocked(p + axis)) {
        p = p + axis;
        continue;
      }
      // Keep walking's lateral substeps for corner steering. Refine vertical
      // contacts so feet and head settle at the actual surface.
      if (axis.y == 0)
        continue;
      float lo = 0, hi = 1;
      while ((hi - lo) * distance > .00005f) {
        float mid = (lo + hi) * .5f;
        if (blocked(p + axis * mid))
          hi = mid;
        else
          lo = mid;
      }
      p = p + axis * lo;
    }
  return p;
}
void World::moveCrowd(double seconds) {
  if (focusFloor < 0 || seconds <= 0)
    return;
  double real = seconds / (1440 / config.dayMinutes);
  int steps = std::max(1, int(std::ceil(real * 30)));
  float dt = float(real / steps);
  std::map<Id, Vec3> serviceEntrances;
  for (int step = 0; step < steps; ++step) {
    crowdGrid.clear();
    for (Id id : nearbyResidents) {
      Vec3 p = position(id);
      crowdGrid[{int(std::floor(p.x)), int(std::floor(p.y / 3)), int(std::floor(p.z))}].push_back(
          id);
    }
    for (Id id : nearbyResidents) {
      auto &r = residents[id];
      auto &b = crowd[id];
      if (r.ladder >= 0 || r.activity == Activity::Sleeping)
        continue;
      if (r.task == TaskKind::Service && r.activity == Activity::Walking && r.target != none &&
          time >= b.serviceCheckAt && !climbing(id) &&
          std::abs(b.pos.y - std::round(b.pos.y / 3) * 3) < .025f) {
        b.serviceCheckAt = time + (1.0 + (id % 7) * .07) * (1440 / config.dayMinutes);
        try {
          auto entrance = serviceEntrances.find(r.target);
          if (entrance == serviceEntrances.end())
            entrance = serviceEntrances.emplace(r.target, serviceApproach(r.target)).first;
          if (length(b.pos - entrance->second) < 1.5f &&
              lineOfSight(b.pos + Vec3{0, 1.5f, 0}, entrance->second + Vec3{0, 1.5f, 0}))
            schedule(time + .01, EventKind::Arrive, id, none, r.routeVersion);
          else if (r.route.empty() || length(r.route.back().p - entrance->second) > .8f) {
            routeTo(id, entrance->second);
            b.detourTime = 0;
            schedule(std::max(time + .01, r.route.back().time), EventKind::Arrive, id, none,
                     r.routeVersion);
          }
        } catch (const std::runtime_error &) {
          // A changed layout can temporarily have no queue standing space.
        }
      }
      if (r.route.empty()) {
        b.pos = r.pos;
        continue;
      }
      if (b.version != r.routeVersion) {
        b.version = r.routeVersion;
        b.next = 1;
        b.detourTime = 0;
      }
      // Landing entrants yield to bodies already travelling along the ladder.
      // Retreat uses normal capsule motion; nobody is pushed through another body.
      bool yielding = false;
      Vec3 retreat{};
      std::size_t entry = b.next;
      if (entry < r.route.size() && entry > 1 && std::abs(r.route[entry].p.y - b.pos.y) > .1f &&
          length(r.route[entry - 1].p - b.pos) < .4f)
        --entry;
      if (entry > 0 && entry < r.route.size() &&
          std::abs(r.route[entry].p.y - r.route[entry - 1].p.y) < .1f &&
          std::abs(b.pos.y - r.route[entry].p.y) < .1f) {
        auto goal = r.route[entry].p;
        auto l = layout(int(std::round(goal.y / 3)));
        for (int ladder = 0; ladder < l.ladderCount(); ++ladder)
          if (length(goal - l.ladder(ladder, goal.y)) < .05f)
            for (Id other : nearbyResidents) {
              if (other == id || !residents[other].alive || residents[other].route.empty())
                continue;
              auto p = position(other);
              if (std::hypot(p.x - goal.x, p.z - goal.z) < .55f && std::abs(p.y - goal.y) < 2.2f) {
                auto at = crowd.find(other);
                bool along = at != crowd.end() && at->second.next < residents[other].route.size() &&
                             std::abs(residents[other].route[at->second.next].p.y - p.y) > .1f;
                bool exiting = std::abs(p.y - goal.y) < .15f && at != crowd.end() &&
                               at->second.next < residents[other].route.size() &&
                               length(residents[other].route[at->second.next].p - goal) > .5f;
                if (along || exiting) {
                  yielding = true;
                  retreat = l.landing(ladder, goal.y);
                  b.next = entry;
                }
              }
            }
      }
      // A shared grid corner is guidance, not a spot every pedestrian must occupy.
      // Skip a nearby horizontal corner only if the entire replacement segment
      // clears static geometry. Actual motion still checks all other bodies.
      while (!yielding && b.next + 1 < r.route.size() && length(r.route[b.next].p - b.pos) < .85f &&
             std::abs(r.route[b.next].p.y - b.pos.y) < .025f &&
             std::abs(r.route[b.next + 1].p.y - b.pos.y) < .025f) {
        Vec3 goal = r.route[b.next + 1].p;
        float distance = length(goal - b.pos);
        if (!std::isfinite(distance) || distance > 16384)
          break;
        int samples = std::max(1, int(std::ceil(distance / .2f)));
        bool clear = true;
        for (int sample = 1; sample <= samples; ++sample)
          if (!clearPosition(b.pos + (goal - b.pos) * (float(sample) / samples))) {
            clear = false;
            break;
          }
        if (!clear)
          break;
        ++b.next;
        b.detourTime = 0;
      }
      while (!yielding && b.next < r.route.size() && length(r.route[b.next].p - b.pos) < .025f &&
             (time >= r.route[b.next].time ||
              length(r.route[b.next].p - r.route[b.next - 1].p) > .01f))
        ++b.next;
      if (b.next >= r.route.size()) {
        r.pos = b.pos;
        continue;
      }
      Vec3 d = (yielding ? retreat : r.route[b.next].p) - b.pos;
      bool vertical = std::abs(d.y) > .1f;
      bool detouring = !vertical && !yielding && b.detourTime > 0;
      if (detouring) {
        d = b.detour;
        b.detourTime = std::max(0.f, b.detourTime - dt);
      }
      Vec3 delta = normalized(d) * std::min(length(d), dt * (vertical ? 3.f : walkingSpeed(id)));
      Vec3 next = moveCapsule(id, b.pos, delta);
      // Try clear, right-biased arcs when another body occupies the direct line.
      // This also handles the last metre into a queue, where the old steering stopped.
      // A waiting occupant owns its destination. Someone crossing toward a different
      // station must still be able to sidestep; otherwise two customers can each
      // cover the other's goal forever. Capsule contacts remain authoritative.
      bool destinationOccupied = false;
      if (!vertical && length(r.route.back().p - b.pos) < 1.2f)
        for (Id other : nearbyResidents)
          if (other != id && residents[other].alive && residents[other].present &&
              length(position(other) - r.route.back().p) < .58f &&
              (residents[other].route.empty() ||
               length(residents[other].route.back().p - r.route.back().p) < .58f)) {
            destinationOccupied = true;
            break;
          }
      if (!vertical && !destinationOccupied && length(next - b.pos) < length(delta) * .7f &&
          length(d) > .08f) {
        b.detourTime = 0;
        Vec3 forward = normalized(Vec3{d.x, 0, d.z}), right{-forward.z, 0, forward.x};
        float best = length(next - b.pos);
        for (float angle : {.55f, 1.05f, 1.57f, -.55f, -1.05f, -1.57f}) {
          Vec3 step = (forward * std::cos(angle) + right * std::sin(angle)) * length(delta);
          auto candidate = moveCapsule(id, b.pos, step);
          float progress = length(candidate - b.pos) * (angle > 0 ? 1.f : .94f);
          if (progress > best && clearPosition(candidate)) {
            next = candidate;
            best = progress;
          }
        }
      }
      if (!vertical && !yielding && !detouring && length(next - b.pos) > length(delta) * .7f &&
          dot(normalized(next - b.pos), normalized(d)) < .75f) {
        b.detour = normalized(next - b.pos);
        b.detourTime = .25f;
      }
      if (length(next - b.pos) > .01f)
        exercise(id, dt * (1440 / config.dayMinutes), vertical ? 1.5f : .2f);
      b.pos = next;
      r.pos = next;
    }
  }
}
float World::moveBody(Id id, Body &body, Vec3 desired, float dt) const {
  dt = std::clamp(dt, 0.f, .1f);
  int steps = std::max(1, int(std::ceil(dt * 120)));
  float impact = 0;
  for (int i = 0; i < steps; ++i) {
    float s = dt / steps, oldY = body.position.y;
    body.velocity.x = desired.x;
    body.velocity.z = desired.z;
    body.velocity.y -= 9.81f * s;
    body.position = moveCapsule(id, body.position, {desired.x * s, 0, desired.z * s}, true, true);
    float dy = body.velocity.y * s;
    bool following = body.grounded && body.velocity.y <= 0;
    float plane = supportHeight(body.position, oldY + (following ? .18f : .0001f), true);
    bool reachedSupport = plane > -9000 && body.velocity.y <= 0 &&
                          (oldY + dy <= plane || (following && oldY - plane <= .18f));
    if (reachedSupport)
      dy = plane - oldY;
    body.position = moveCapsule(id, body.position, {0, dy, 0}, true, true);
    // A single sweep step computes this same sum when unobstructed. Preserve
    // small contacts at high frame rates; only longer subdivided moves round.
    float rounding = std::abs(dy) > .12f ? .00025f : 0.f;
    bool clipped = std::abs(body.position.y - (oldY + dy)) > rounding;
    body.grounded = false;
    if (body.velocity.y <= 0 && (reachedSupport || clipped)) {
      // A blocked upward step cannot place the feet on an inaccessible support.
      body.grounded = dy <= 0 || !clipped;
      if (body.grounded && !following)
        impact = std::max(impact, -body.velocity.y);
    }
    if (clipped || reachedSupport)
      body.velocity.y = 0;
  }
  return impact;
}
int World::nearbyLadder(Id id) const {
  Vec3 p = position(id);
  auto l = layout();
  if (std::abs(p.y - std::round(p.y / 3) * 3) > .15f)
    return -1;
  for (int i = 0; i < l.ladderCount(); ++i)
    if (length(p - l.ladder(i, p.y)) < 2.2f)
      return i;
  return -1;
}
void World::grabLadder(Id id) {
  auto &r = residents.at(id);
  int l = nearbyLadder(id);
  if (r.lift != none || r.ambulance != none || r.carriedBy != none || r.medicalDuty != none ||
      l < 0 || !r.alive || !r.present || r.vehicle != none || r.surrendered || inCustody(id))
    throw std::runtime_error("Approach a ladder landing first");
  Vec3 p = position(id);
  clearPhysics(id);
  stopPersonalUse(id);
  clockOut(id);
  leaveQueue(id);
  r.route.clear();
  ++r.routeVersion;
  r.pos = p;
  r.task = TaskKind::None;
  r.activity = Activity::Idle;
  r.ladder = l;
  r.ladderExit = false;
  r.ladderWait = false;
  r.ladderTarget = -1;
  r.ladderDirection = 0;
}
void World::releaseLadder(Id id) {
  auto &r = residents.at(id);
  if (r.ladder < 0)
    return;
  if (std::abs(r.pos.y - std::round(r.pos.y / 3) * 3) > .15f)
    throw std::runtime_error("Reach a floor landing before dismounting");
  auto layoutHere = layout(int(std::round(r.pos.y / 3)));
  if (!layoutHere.supported(layoutHere.landing(r.ladder, r.pos.y)))
    throw std::runtime_error("structure.error.floor");
  r.ladderExit = true;
}
void World::climb(Id id, float direction, float seconds) {
  auto &r = residents.at(id);
  if (r.ladder < 0 || inCustody(id))
    return;
  seconds = std::clamp(seconds, 0.f, .1f);
  Vec3 p = position(id);
  auto l = layout();
  Vec3 target =
      r.ladderExit ? l.landing(r.ladder, std::round(p.y / 3) * 3) : l.ladder(r.ladder, p.y);
  if (r.ladderExit && !layout(int(std::round(p.y / 3))).supported(target)) {
    r.ladderExit = false;
    return;
  }
  Vec3 d = target - p;
  if (length(d) > .015f)
    p = moveCapsule(id, p, normalized(d) * std::min(length(d), seconds * 2.2f));
  else if (r.ladderExit) {
    r.ladder = -1;
    r.ladderExit = false;
  } else {
    int sign = direction > .1f ? 1 : direction < -.1f ? -1 : 0;
    if (!sign) {
      r.ladderWait = false;
      r.ladderDirection = 0;
    }
    if (sign && !r.ladderWait) {
      if (sign != r.ladderDirection) {
        r.ladderTarget = std::clamp(sign > 0 ? int(std::floor((p.y + .001f) / 3)) + 1
                                             : int(std::ceil((p.y - .001f) / 3)) - 1,
                                    0, config.floors - 1);
        r.ladderDirection = sign;
      }
      float targetY = r.ladderTarget * 3.f;
      float y = sign > 0 ? std::min(p.y + seconds * 3.f, targetY)
                         : std::max(p.y - seconds * 3.f, targetY);
      p = moveCapsule(id, p, {0, y - p.y, 0});
      if (std::abs(p.y - targetY) < .001f)
        r.ladderWait = true;
    }
  }
  if (length(p - position(id)) > .01f)
    exercise(id, seconds * (1440 / config.dayMinutes), 1.5f);
  r.pos = p;
  if (crowd.contains(id))
    crowd[id].pos = p;
}
bool World::climbing(Id id) const {
  auto &r = residents.at(id);
  if (r.ladder >= 0)
    return true;
  Vec3 p = position(id);
  if (std::abs(p.y - std::round(p.y / 3) * 3) < .05f)
    return false;
  for (int i = 0; i < layout().ladderCount(); ++i)
    if (length(p - layout().ladder(i, p.y)) < .4f)
      return true;
  return false;
}
} // namespace mega
