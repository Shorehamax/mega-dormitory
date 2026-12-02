#include "json.hpp"
#include "mega/world.hpp"
#include <fstream>
#include <iterator>
#include <zstd.h>
namespace mega {
using nlohmann::json;
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Vec3, x, y, z)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Config, floors, population, seed, mode, dayMinutes,
                                                scarcity, startingCash, aggression, bedsPerFloor,
                                                supplies, wardensPerThousand, layoutVersion,
                                                floorWidth, floorDepth, lobbyWidth, lobbyDepth,
                                                accidentRate, fertility)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(DeckCut, x0, x1, z0, z1)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(FloorPlan, width, depth, deck, openings,
                                              slabIntegrity, slabDebris)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(InteriorWall, id, owner, floor, a, b, door, active,
                                               doorWidth, doorOffset, integrity)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(StructuralWork, id, actor, payer, workshop, escrow,
                                                team, wall, material, hauler, floor, kind, state,
                                                site, budget, spent, remaining, total, workedAt,
                                                supplied, attendance, blocked, transport,
                                                replacesWall, opening)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(CrewContract, id, team, work, kind, active,
                                                attendance, workshop)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ConstructionTeam, id, workshop, foreman, work,
                                                members, contract)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Expansion, id, owner, contractor, worker, escrow,
                                                floor, width, depth, budget, paid, remaining,
                                                totalWork, complete, site, workAt, workshop,
                                                material, materials, supplied, cancelled)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Account, balance, name)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Transfer, time, from, to, amount, reason)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Waypoint, p, time)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Routine, shiftStart, shiftHours, sleepStart,
                                                sleepHours, daysOff, workSince, unpaidWages,
                                                wageClaims)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Appearance, primary, secondary, style, accessory)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(HomeStyle, frame, linen, blanket, closet, curtain,
                                                closetOpen)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Personality, generosity, conscience, courage,
                                                sociability)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SocialChoice, kind, other, subject, time, willing,
                                                reason)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
    Resident, id, account, home, employer, jobSite, name, age, sex, pos, route, routeVersion,
    activity, role, task, target, queuedAt, carrying, opponent, escort, hunger, thirst, energy,
    health, happiness, strength, aggression, needsAt, terminalUntil, nextHit, releaseAt, terminal,
    alive, present, surrendered, items, hourlyWage, automatic, interests, hygiene, bladder, outfit,
    vehicle, routine, ladder, ladderExit, ladderWait, ladderTarget, ladderDirection, ambulance,
    medicalDuty, carriedBy, bodyCarrying, medicalProvider, medicalTier, medicalUntil, infectedAt,
    immuneUntil, surrenderUntil, personality)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(LifeState, born, partner, mother, father,
                                                pregnantUntil, nextBirthAttempt, pregnancyFather,
                                                nextConception, wantsChildren, proposedBy, proposalUntil,
                                                guardian, guardianOfferedBy, guardianCandidate,
                                                 guardianOfferUntil, careSponsor, careEscort,
                                                 careDestination, careUntil, careRetryAt, careBed,
                                                careStarted, formerGuardian, successor)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Ambulance, id, provider, patient, medic, pilot,
                                                guard, state, tier, pos, landing, route, readyAt)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Remains, resident, carrier, storage, worker,
                                                destination, ambulance, lift, pos, diedAt,
                                                burnUntil, cremated, lost, burnRemaining,
                                                burnWorkedAt, look)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(LocalName, en, fr, zh)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(HousingUnit, owner, tenant, floor, bed, rent, price,
                                                listed, active, decor, paidUntil, arrears, custom,
                                                location)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Service, resident, until, remaining, price, station,
                                                sponsor)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Facility, id, owner, manager, kind, floor, pos,
                                                stations, stock, price, duration, open, queue,
                                                serving, stops, whitelist, subscriptionPrice,
                                                subscribers, askingPrice, staffRole, staffNeeded,
                                                opensAt, openHours, publicAccess, employees,
                                                autoRestock, hiring, wageOffer, condition, waste,
                                                demolished, fuelStock, fuelPrice)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Item, id, owner, carrier, kind, pos, consumed,
                                                order, cleanliness, durability, reservedAt, look,
                                                stolenFrom, quantity, askingPrice, seller, storedAt,
                                                sharedWith, storageSlot)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Order, id, buyer, shop, courier, item, escrow, product, price,
                                   deliveryFee, state, placed, delivered)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Freight, id, facility, worker, item, escrow,
                                                quantity, cost, fee, state, placed, waste, source,
                                                readyAt, origin, landing, lostQuantity)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(LiftCall, resident, from, to, called)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(LiftPassenger, resident, destination, from, seat,
                                                start, until, exiting, viaThreshold)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(LiftCar, id, facility, y, startY, targetY, departAt, arriveAt,
                                   doorsUntil, moving, calls, passengers)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(LiftJourney, lift, destination, goal, task, target)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(BodyPlatform, id, freight, offset)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Repair, id, facility, worker, escrow, workshop,
                                                partItem, budget, remaining, workedAt, parts,
                                                complete, payer, spent, cancelled)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(SmokeLayer, pos, density)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Fire, id, facility, worker, station, payer, escrow,
                                                heat, smoke, fuel, started, updated, budget, paid,
                                                contained, out, spreadExposure, smokeLayers)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(FireSpray, fire, item, workedAt)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(EstateDebt, creditor, remaining)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Estate, id, deceased, beneficiary, openedAt,
                                                reviewAt, acceptedAt, accepted, distributed,
                                                inheritedDebt, candidates, declined, debts,
                                                belongings)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(PersonalUse, item, ingredient, remaining, workedAt, origin)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(LooseBody, velocity, pusher, justified, updated)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(FallingItem, speed, updated)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Company, id, owner, account, leader, name,
                                                assignments, completed, revenue, shares, parent,
                                                autoExpand, nextExpansionAt)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ShareOffer, id, company, seller, units, unitPrice,
                                                capital, active)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Acquisition, id, buyer, target, proposer, escrow,
                                                price, expires, state, ballots)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(WorkspaceLease, id, company, facility, landlord,
                                                manager, escrow, dailyRent, deposit, arrears,
                                                nextDue, missedDays, active)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(OfficeOrder, id, facility, worker, escrow, role,
                                                brief, budget, remaining, total, workAt, due,
                                                submitted, quality, submission, client, employer,
                                                liveRequests, tickets, dispatched, outcomes)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(EncounterMemory, kind, actor, time, changeA,
                                                changeB, knownToA, knownToB)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Relationship, a, b, trust, lastTalk, sharedInterest,
                                                lastAid, conversations, regardA, regardB, memories,
                                                lastInformation)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Education, skills, lessons, answers, subject, seed,
                                                lastDay, school)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(StorageLease, id, facility, holder, custodian,
                                                household, slot, dailyRent, arrears, paidUntil,
                                                active, released, open, items, arrearsPayee)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(HouseholdSupply, id, household, recipient, buyer,
                                                item, order, kind, state, created, expires,
                                                nextAttempt, budget, spent, where, attempts, reason)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Household, id, founder, members, invitations,
                                                dependents)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(EconomicVisit, kind, facility, counterparty, role,
                                                price, shiftStart, expires)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(
    ResidentPlan, nextDaily, nextRecreation, plannedLeisure, nextShopping, nextCareer, nextBusiness,
    nextListing, tradeDeadline, lastCareer, reserve, spentToday, tradePrice, day, tradeRetries,
    order, tradeItem, seller, lastBusiness, wanted, action, nextHousehold, helpDeadline, helpTarget,
    helpRetries, supply, storageItem, storageDeadline, nextStorage, storageGroup, nextEstate,
    economicVisit, savingsTarget, savingsGoal, lastChange, changedFacility, skippedService,
    changedAt, serviceRetryAt)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Information, id, kind, channel, subject, origin,
                                                via, suspect, observedAt, learnedAt, where, price,
                                                stock, waiting, detail, available, locationKnown)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Message, from, to, time, text, read, hasInformation,
                                                information)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Vehicle, id, owner, dealer, driver, bay, kind, pos,
                                                yaw, speed, condition, askingPrice, originalPrice,
                                                look, fuel, verticalSpeed, pitch, airborne,
                                                towTruck, freightLift, road, towing, towedBy,
                                                updatedAt, nextImpact, garage)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(VehicleLiftCall, vehicle, driver, from, to, called)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(RoadLink, id, facility, kind, from, to, pos, width,
                                                length, loadLimit, active, moving, height,
                                                startHeight, targetHeight, departAt, arriveAt,
                                                doorsUntil, occupant, calls)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(DrivePoint, pos, link, destination)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(VehicleJourney, vehicle, driver, path, next, goal,
                                                blockedAt, autoExit, reversing, parkingDestination,
                                                backupOrigin, recoveryUntil, recoveries)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(VehicleJob, id, customer, vehicle, workshop, worker,
                                                truck, escrow, tow, parts, state, budget, remaining,
                                                workedAt, startingCondition, retrofit, payer)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(ParkingBay, id, facility, vehicle, pos, width, dailyPrice,
                                   paidUntil)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Testimony, witness, offenderPosition, seenAt,
                                                confidence, identifies, filed, bodyOnly, seenScene)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(EvidenceReceipt, id, item, incident, owner, carrier,
                                                locker, claimed)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(PrisonRescue, target, tool, incident, workedAt,
                                                progress)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(CustodyRecord, resident, guard, jail, bookedAt,
                                                sentenceUntil, escapeAt, escapeProgress, active,
                                                escaped, charges, careAt, cuffed)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Incident, id, offender, victim, warden, kind, pos,
                                                time, resolved, threat, reported, inspected,
                                                discovered, suspect, item, reporter, confidence,
                                                lastKnown, seenAt, reportedAt, witnesses,
                                                searchAfter, scene, sceneLocated, remoteProperty,
                                                evictionWork)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Project, id, owner, facility, worker, escrow, state,
                                                budget, spent, compensation, remaining, affected,
                                                consented, demolition, offer, newConstruction,
                                                materialsDelivered, materialItem, source,
                                                contractor, materials, workAt, blocked, payer,
                                                cancelled, openBeforeDemolition, noticedTitle,
                                                noticedTenancies, refused, demands, ownerBuyout,
                                                noticedLease, leaseRepresentative, leaseOffer,
                                                leaseDemand, leaseAccepted, leaseRefused)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(EvictionHarm, actor, victim, at, injury, fatal)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(HousingWork, id, actor, payer, contractor, workshop,
                                                worker, home, escrow, material, replacement, kind,
                                                state, budget, offer, floor, width, depth, site,
                                                remaining, total, workedAt, supplied, forced,
                                                consented, cancelled, ownerOffer, demands, refused,
                                                offeredOwner, offeredTenant, blocked, movingDemand,
                                                relocationArrived, replacementOwner, replacementRent,
                                                evictionIncident, evictionYieldUntil, evictionHarm)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Governance, askingPrice, successor, retiring,
                                                reviewedDay)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(VideoJob, id, worker, client, employer, escrow, timeline, score,
                                   submitted, budget, deadline)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(News, time, key, subject, other, serial)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Event, time, seq, kind, id, other, version)
static std::uint32_t frameTag(const char *p) {
  return std::uint32_t(static_cast<unsigned char>(p[0])) |
         (std::uint32_t(static_cast<unsigned char>(p[1])) << 8) |
         (std::uint32_t(static_cast<unsigned char>(p[2])) << 16) |
         (std::uint32_t(static_cast<unsigned char>(p[3])) << 24);
}
void World::save(const std::filesystem::path &path) const {
  if (!browserSourcePath.empty()) {
    std::error_code error;
    if (std::filesystem::absolute(path).lexically_normal() == browserSourcePath ||
        std::filesystem::equivalent(path, browserSourcePath, error))
      throw std::runtime_error("import.error.destination");
  }
  validate();
  json j = {{"schema", 1},
            {"config", config},
            {"floorPlans", floorPlans},
            {"interiorWalls", interiorWalls},
            {"structuralWorks", structuralWorks},
            {"constructionTeams", constructionTeams},
            {"crewContracts", crewContracts},
            {"expansions", expansions},
            {"time", time},
            {"rng", rng},
            {"sequence", sequence},
            {"newsSequence", newsSequence},
            {"player", player},
            {"dormOwner", dormOwner},
            {"governance", governance},
            {"dormAccount", dormAccount},
            {"gameOver", gameOver},
            {"endReason", endReason},
            {"saveName", saveName},
            {"browserArchive", browserArchive},
            {"importReport", importReport},
            {"accounts", accounts},
            {"ledger", ledger},
            {"residents", residents},
            {"lives", lives},
            {"births", births},
            {"partnerships", partnerships},
            {"nextLifecycleAt", nextLifecycleAt},
            {"lastLifecycleDay", lastLifecycleDay},
            {"names", names},
            {"housing", housing},
            {"housingWorks", housingWorks},
            {"residentHomes", residentHomes},
            {"facilities", facilities},
            {"items", items},
            {"personalUses", personalUses},
            {"vehicles", vehicles},
            {"roads", roads},
            {"vehicleJourneys", vehicleJourneys},
            {"vehicleJobs", vehicleJobs},
            {"nextVehicleAt", nextVehicleAt},
            {"ambulances", ambulances},
            {"remains", remains},
            {"looseBodies", looseBodies},
            {"airborneRemains", airborneRemains},
            {"airborneItems", airborneItems},
            {"nextPhysicsAt", nextPhysicsAt},
            {"bodyPlatforms", bodyPlatforms},
            {"parking", parking},
            {"orders", orders},
            {"residentPlans", residentPlans},
            {"householdSupplies", householdSupplies},
            {"freight", freight},
            {"lifts", lifts},
            {"officeOrders", officeOrders},
            {"companies", companies},
            {"shareOffers", shareOffers},
            {"acquisitions", acquisitions},
            {"equityHeirs", equityHeirs},
            {"personalHeirs", personalHeirs},
            {"estates", estates},
            {"workspaceLeases", workspaceLeases},
            {"workspaceOffers", workspaceOffers},
            {"repairs", repairs},
            {"fires", fires},
            {"fireSprays", fireSprays},
            {"nextAccidentAt", nextAccidentAt},
            {"liftJourneys", liftJourneys},
            {"lastEconomyDay", lastEconomyDay},
            {"messages", messages},
            {"socialChoices", socialChoices},
            {"informationSequence", informationSequence},
            {"residentInformation", residentInformation},
            {"relationships", relationships},
            {"households", households},
            {"storageLeases", storageLeases},
            {"education", education},
            {"incidents", incidents},
            {"evidenceReceipts", evidenceReceipts},
            {"custodyRecords", custodyRecords},
            {"prisonRescues", prisonRescues},
            {"projects", projects},
            {"videos", videos},
            {"news", news}};
  // Save the actual nearby crowd positions and their remaining path, not a
  // stale interpolation deadline that would teleport them after loading.
  for (const auto &[id, b] : crowd) {
    auto r = residents[id];
    r.pos = b.pos;
    if (!r.route.empty()) {
      std::vector<Waypoint> remaining{{b.pos, time}};
      double at = time;
      Vec3 p = b.pos;
      for (std::size_t n = b.next; n < r.route.size(); ++n) {
        double speed = std::abs(r.route[n].p.y - p.y) > .1f ? 3.0 : walkingSpeed(id);
        at += length(r.route[n].p - p) / speed * (1440 / config.dayMinutes);
        p = r.route[n].p;
        remaining.push_back({p, at});
      }
      r.route = std::move(remaining);
    }
    j["residents"][id] = r;
  }
  for (auto &r : residents) {
    j["residents"][r.id]["leaving"] = r.leaving;
    j["residents"][r.id]["waitSince"] = r.waitSince;
    j["residents"][r.id]["lift"] = r.lift;
    j["residents"][r.id]["lethalThreat"] = r.lethalThreat;
    j["residents"][r.id]["personalWaste"] = r.personalWaste;
    j["residents"][r.id]["fitness"] = r.fitness;
  }
  auto copy = events;
  std::vector<Event> pending;
  while (!copy.empty()) {
    pending.push_back(copy.top());
    copy.pop();
  }
  j["events"] = pending;
  auto raw = json::to_cbor(j);
  if (raw.size() > 512 * 1024 * 1024ULL)
    throw std::runtime_error("Save exceeds supported size");
  std::vector<char> compressed(ZSTD_compressBound(raw.size()));
  auto ctx = ZSTD_createCCtx();
  if (!ctx)
    throw std::runtime_error("Cannot allocate save compressor");
  ZSTD_CCtx_setParameter(ctx, ZSTD_c_compressionLevel, 3);
  ZSTD_CCtx_setParameter(ctx, ZSTD_c_checksumFlag, 1);
  auto n = ZSTD_compress2(ctx, compressed.data(), compressed.size(), raw.data(), raw.size());
  ZSTD_freeCCtx(ctx);
  if (ZSTD_isError(n))
    throw std::runtime_error("Save compression failed");
  if (!path.parent_path().empty())
    std::filesystem::create_directories(path.parent_path());
  auto tmp = path;
  tmp += ".tmp";
  auto backup = path;
  backup += ".bak";
  {
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    f.write("MDORM001", 8);
    f.write(compressed.data(), static_cast<std::streamsize>(n));
    f.flush();
    if (!f)
      throw std::runtime_error("Cannot write save");
  }
  auto meta = path;
  meta += ".meta.json";
  auto backupMeta = backup;
  backupMeta += ".meta.json";
  bool repairing = !recoveredSavePath.empty() &&
                   recoveredSavePath == std::filesystem::absolute(path).lexically_normal();
  if (std::filesystem::exists(path) && !repairing) {
    std::filesystem::copy_file(path, backup, std::filesystem::copy_options::overwrite_existing);
    std::error_code ignored;
    std::filesystem::copy_file(meta, backupMeta, std::filesystem::copy_options::overwrite_existing,
                               ignored);
  }
  std::filesystem::rename(tmp, path);
  if (repairing)
    recoveredSavePath.clear();
  // The world file remains authoritative if advisory metadata cannot be written.
  try {
    json info = {{"version", 1},           {"name", saveName},
                 {"time", time},           {"floors", config.floors},
                 {"population", living()}, {"mode", int(config.mode)},
                 {"bytes", n + 8},         {"frameTag", frameTag(compressed.data() + n - 4)}};
    auto temporary = meta;
    temporary += ".tmp";
    std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
    out << info.dump();
    out.flush();
    if (!out)
      throw std::runtime_error("Cannot write slot metadata");
    out.close();
    std::filesystem::rename(temporary, meta);
  } catch (const std::exception &) {
  }
}
SaveInfo World::inspectSave(const std::filesystem::path &path) {
  SaveInfo info;
  std::error_code error;
  auto actual = path;
  if (!std::filesystem::is_regular_file(actual, error)) {
    actual += ".bak";
    info.backup = true;
  }
  if (!std::filesystem::is_regular_file(actual, error))
    return info;
  info.available = true;
  auto meta = actual;
  meta += ".meta.json";
  try {
    if (std::filesystem::file_size(meta) > 8192)
      return info;
    std::ifstream input(meta, std::ios::binary);
    auto data = json::parse(input);
    if (data.at("version") != 1 ||
        data.at("bytes").get<std::uint64_t>() != std::filesystem::file_size(actual))
      return info;
    std::ifstream world(actual, std::ios::binary);
    char header[8], tag[4];
    world.read(header, 8);
    world.seekg(-4, std::ios::end);
    world.read(tag, 4);
    if (!world || std::string(header, 8) != "MDORM001" ||
        data.at("frameTag").get<std::uint32_t>() != frameTag(tag))
      return info;
    auto name = data.at("name").get<std::string>();
    auto at = data.at("time").get<double>();
    int floors = data.at("floors").get<int>(), population = data.at("population").get<int>(),
        mode = data.at("mode").get<int>();
    if (name.size() > 160 || name.find_first_of("\r\n\t") != std::string::npos ||
        name.find('\0') != std::string::npos || !std::isfinite(at) || at < 0 || floors < 1 ||
        floors > 10000 || population < 0 || population > 500000 || mode < 0 || mode > 2)
      return info;
    info.name = std::move(name);
    info.time = at;
    info.floors = floors;
    info.population = population;
    info.mode = Mode(mode);
    info.metadata = true;
  } catch (const std::exception &) {
  }
  return info;
}
static World readSave(const std::filesystem::path &path) {
  auto actual = path;
  auto size = std::filesystem::file_size(actual);
  if (size < 8 || size > 256 * 1024 * 1024ULL)
    throw std::runtime_error("Invalid save size");
  std::ifstream f(actual, std::ios::binary);
  std::vector<char> bytes((std::istreambuf_iterator<char>(f)), {});
  if (std::string(bytes.data(), 8) != "MDORM001")
    throw std::runtime_error("Unsupported save header");
  auto rawSize = ZSTD_getFrameContentSize(bytes.data() + 8, bytes.size() - 8);
  if (rawSize == ZSTD_CONTENTSIZE_ERROR || rawSize == ZSTD_CONTENTSIZE_UNKNOWN ||
      rawSize > 512 * 1024 * 1024ULL)
    throw std::runtime_error("Invalid save payload size");
  std::vector<std::uint8_t> raw(rawSize);
  auto n = ZSTD_decompress(raw.data(), raw.size(), bytes.data() + 8, bytes.size() - 8);
  if (ZSTD_isError(n) || n != raw.size())
    throw std::runtime_error("Save checksum or decompression failed");
  auto j = json::from_cbor(raw);
  if (j.at("schema") != 1)
    throw std::runtime_error("Unsupported save schema");
  World w;
#define READ(field) j.at(#field).get_to(w.field)
  READ(config);
  if (!j.at("config").contains("accidentRate"))
    w.config.accidentRate = 0;
  if (!j.at("config").contains("layoutVersion"))
    w.config.layoutVersion = 1;
  if (j.contains("floorPlans"))
    j.at("floorPlans").get_to(w.floorPlans);
  else
    for (int f = 0; f < w.config.floors; ++f)
      w.floorPlans.push_back({f == 0 ? w.config.lobbyWidth : w.config.floorWidth,
                              f == 0 ? w.config.lobbyDepth : w.config.floorDepth});
  if (j.contains("expansions"))
    j.at("expansions").get_to(w.expansions);
  READ(time);
  READ(rng);
  READ(sequence);
  w.newsSequence = j.value("newsSequence", std::uint64_t(0));
  READ(player);
  READ(dormOwner);
  if (j.contains("governance"))
    j.at("governance").get_to(w.governance);
  READ(dormAccount);
  READ(gameOver);
  READ(endReason);
  w.saveName = j.value("saveName", std::string{});
  w.browserArchive = j.value("browserArchive", std::string{});
  if (j.contains("importReport"))
    j.at("importReport").get_to(w.importReport);
  READ(accounts);
  READ(ledger);
  READ(residents);
  for (auto &r : w.residents) {
    r.leaving = j["residents"][r.id].value("leaving", false);
    r.waitSince = j["residents"][r.id].value("waitSince", w.time);
    r.lift = j["residents"][r.id].value("lift", none);
    r.lethalThreat = j["residents"][r.id].value("lethalThreat", false);
    r.personalWaste = j["residents"][r.id].value("personalWaste", 0);
    r.fitness = std::clamp(j["residents"][r.id].value("fitness", 0.f), 0.f, 100.f);
  }
  if (j.contains("lives")) {
    j.at("lives").get_to(w.lives);
    if (w.lives.size() != w.residents.size())
      throw std::runtime_error("family.error.state");
  }
  else
    w.restoreBrowserLifecycle();
  w.births = j.value("births", w.births);
  w.partnerships = j.value("partnerships", w.partnerships);
  w.nextLifecycleAt = j.value("nextLifecycleAt", -1.0);
  w.lastLifecycleDay = j.value("lastLifecycleDay", -1.0);
  w.rebuildLifecycle();
  READ(names);
  READ(housing);
  if (j.contains("housingWorks"))
    j.at("housingWorks").get_to(w.housingWorks);
  for (Id i = 0; i < Id(w.housing.size()); ++i)
    w.floorHomes[w.housing[i].floor].push_back(i);
  READ(residentHomes);
  READ(facilities);
  if (j.contains("companies")) {
    j.at("companies").get_to(w.companies);
    for (std::size_t i = 0; i < w.companies.size(); ++i)
      if (!j.at("companies").at(i).contains("shares")) {
        auto &c = w.companies[i];
        if (c.owner < 0 || std::size_t(c.owner) >= w.residents.size())
          throw std::runtime_error("Invalid legacy company owner");
        c.shares[w.residents[c.owner].account] = 10000;
      }
  }
  if (j.contains("shareOffers"))
    j.at("shareOffers").get_to(w.shareOffers);
  if (j.contains("acquisitions"))
    j.at("acquisitions").get_to(w.acquisitions);
  if (j.contains("personalHeirs"))
    j.at("personalHeirs").get_to(w.personalHeirs);
  if (j.contains("estates"))
    j.at("estates").get_to(w.estates);
  if (j.contains("equityHeirs"))
    j.at("equityHeirs").get_to(w.equityHeirs);
  if (j.contains("workspaceLeases"))
    j.at("workspaceLeases").get_to(w.workspaceLeases);
  if (j.contains("workspaceOffers"))
    j.at("workspaceOffers").get_to(w.workspaceOffers);
  if (!j.contains("companies"))
    w.setupCompanies();
  for (const auto &l : w.workspaceLeases)
    if (l.active && !w.leasedWorkspaces.emplace(l.facility, l.id).second)
      throw std::runtime_error("Duplicate workspace lease");
  if (j.contains("fires"))
    j.at("fires").get_to(w.fires);
  if (j.contains("fireSprays"))
    j.at("fireSprays").get_to(w.fireSprays);
  w.nextAccidentAt = j.value("nextAccidentAt", w.time + 3600);
  for (const auto &f : w.fires)
    if (!f.out && !w.activeFires.emplace(f.facility, f.id).second)
      throw std::runtime_error("Duplicate active fire");
  READ(items);
  w.rebuildItemOffers();
  if (j.contains("personalUses"))
    j.at("personalUses").get_to(w.personalUses);
  READ(vehicles);
  for (std::size_t i = 0; i < w.vehicles.size(); ++i)
    if (!j.at("vehicles")[i].contains("fuel"))
      w.vehicles[i].fuel = w.vehicles[i].kind == VehicleKind::Bicycle   ? 0
                           : w.vehicles[i].kind == VehicleKind::Scooter ? 8
                                                                        : 40;
  if (j.contains("roads"))
    j.at("roads").get_to(w.roads);
  if (j.contains("vehicleJourneys"))
    j.at("vehicleJourneys").get_to(w.vehicleJourneys);
  if (j.contains("vehicleJobs"))
    j.at("vehicleJobs").get_to(w.vehicleJobs);
  w.nextVehicleAt = j.value("nextVehicleAt", -1.0);
  if (j.contains("ambulances"))
    j.at("ambulances").get_to(w.ambulances);
  if (j.contains("remains"))
    j.at("remains").get_to(w.remains);
  if (j.contains("looseBodies"))
    j.at("looseBodies").get_to(w.looseBodies);
  if (j.contains("airborneRemains"))
    j.at("airborneRemains").get_to(w.airborneRemains);
  if (j.contains("airborneItems"))
    j.at("airborneItems").get_to(w.airborneItems);
  w.nextPhysicsAt = j.value("nextPhysicsAt", -1.0);
  if (j.contains("bodyPlatforms"))
    j.at("bodyPlatforms").get_to(w.bodyPlatforms);
  READ(parking);
  READ(orders);
  if (j.contains("interiorWalls"))
    j.at("interiorWalls").get_to(w.interiorWalls);
  if (j.contains("structuralWorks"))
    j.at("structuralWorks").get_to(w.structuralWorks);
  if (j.contains("constructionTeams"))
    j.at("constructionTeams").get_to(w.constructionTeams);
  if (j.contains("crewContracts"))
    j.at("crewContracts").get_to(w.crewContracts);
  if (j.contains("householdSupplies"))
    j.at("householdSupplies").get_to(w.householdSupplies);
  if (j.contains("residentPlans"))
    j.at("residentPlans").get_to(w.residentPlans);
  if (j.contains("freight"))
    j.at("freight").get_to(w.freight);
  if (j.contains("repairs")) {
    j.at("repairs").get_to(w.repairs);
    if (std::any_of(w.repairs.begin(), w.repairs.end(),
                    [](const Repair &repair) { return repair.payer == none; })) {
      std::unordered_map<Id, Id> repairPayers;
      for (const auto &transfer : w.ledger)
        if (transfer.reason == "repair-escrow")
          repairPayers.try_emplace(transfer.to, transfer.from);
      for (auto &repair : w.repairs)
        if (repair.payer == none && repairPayers.contains(repair.escrow))
          repair.payer = repairPayers.at(repair.escrow);
    }
  }
  if (j.contains("officeOrders")) {
    j.at("officeOrders").get_to(w.officeOrders);
    for (auto &o : w.officeOrders) {
      if (o.employer == none)
        o.employer = w.operatingAccount(o.facility);
      if (!o.submitted)
        w.activeOfficeOrders[o.worker] = o.id;
    }
  }
  if (j.contains("lifts"))
    j.at("lifts").get_to(w.lifts);
  if (j.contains("liftJourneys"))
    j.at("liftJourneys").get_to(w.liftJourneys);
  w.lastEconomyDay = j.value("lastEconomyDay", int(w.time / 86400));
  READ(messages);
  if (j.contains("socialChoices"))
    j.at("socialChoices").get_to(w.socialChoices);
  w.informationSequence = j.value("informationSequence", std::uint64_t(0));
  if (j.contains("residentInformation"))
    j.at("residentInformation").get_to(w.residentInformation);
  w.rebuildInformationMail();
  if (j.contains("relationships"))
    j.at("relationships").get_to(w.relationships);
  if (j.contains("households"))
    j.at("households").get_to(w.households);
  w.rebuildHouseholds();
  w.rebuildHouseholdSupplies();
  if (j.contains("storageLeases"))
    j.at("storageLeases").get_to(w.storageLeases);
  w.rebuildStorage();
  if (j.contains("education"))
    j.at("education").get_to(w.education);
  READ(incidents);
  for (std::size_t i = 0; i < w.incidents.size(); ++i)
    if (!j.at("incidents").at(i).contains("suspect")) {
      auto &c = w.incidents[i];
      c.suspect = c.offender;
      c.lastKnown = c.pos;
      c.seenAt = c.time;
      c.reportedAt = c.time;
    }
  for (std::size_t i = 0; i < w.incidents.size(); ++i) {
    auto &c = w.incidents[i];
    const auto &old = j.at("incidents").at(i);
    if (!old.contains("scene")) {
      c.scene = c.pos;
      c.sceneLocated = c.reported || c.inspected;
    }
    for (std::size_t n = 0; n < c.witnesses.size(); ++n)
      if (!old.at("witnesses").at(n).contains("seenScene"))
        c.witnesses[n].seenScene = c.pos;
  }
  if (j.contains("evidenceReceipts"))
    j.at("evidenceReceipts").get_to(w.evidenceReceipts);
  if (j.contains("custodyRecords"))
    j.at("custodyRecords").get_to(w.custodyRecords);
  if (j.contains("prisonRescues"))
    j.at("prisonRescues").get_to(w.prisonRescues);
  READ(projects);
  READ(videos);
  READ(news);
  for (auto &entry : w.news)
    w.newsSequence = std::max(w.newsSequence, entry.serial);
  for (auto &entry : w.news)
    if (entry.serial == 0)
      entry.serial = ++w.newsSequence;
  if (j.contains("remains"))
    for (std::size_t i = 0; i < w.remains.size(); ++i) {
      auto &body = w.remains[i];
      if (!j.at("remains").at(i).contains("look") && body.resident >= 0 &&
          std::size_t(body.resident) < w.residents.size()) {
        Id outfit = w.residents[body.resident].outfit;
        if (outfit >= 0 && std::size_t(outfit) < w.items.size())
          body.look = w.items[outfit].look;
      }
    }
#undef READ
  for (auto &e : j.at("events").get<std::vector<Event>>()) {
    if (!std::isfinite(e.time) || e.time < w.time || e.seq >= w.sequence || int(e.kind) < 0 ||
        int(e.kind) > int(EventKind::LifecycleTick))
      throw std::runtime_error("Invalid saved event");
    bool service = e.kind == EventKind::FinishService;
    if (e.id < 0 || std::size_t(e.id) >= (service ? w.facilities.size() : w.residents.size()) ||
        (service && (e.other < 0 || std::size_t(e.other) >= w.residents.size())))
      throw std::runtime_error("Invalid event target");
    w.events.push(e);
  }
  for (auto &facility : w.facilities) {
    w.floorFacilities[facility.floor].push_back(facility.id);
    std::set<int> used;
    for (auto &service : facility.serving) {
      if (service.station < 0) {
        int slot = 0;
        while (used.contains(slot))
          ++slot;
        service.station = slot;
      }
      used.insert(service.station);
    }
  }
  bool hasLifecycleEvent = false;
  auto queuedEvents = w.events;
  while (!queuedEvents.empty()) {
    auto e = queuedEvents.top();
    queuedEvents.pop();
    if (e.kind == EventKind::LifecycleTick && e.time == w.nextLifecycleAt)
      hasLifecycleEvent = true;
  }
  if (!hasLifecycleEvent) {
    w.nextLifecycleAt = -1;
    w.ensureLifecycleTick();
  }
  w.validate();
  // Older native saves could retain an explicit guardian after death or departure.
  for (const auto &[id, life] : w.lives)
    if (life.guardian != none &&
        (!w.residents[life.guardian].alive || !w.residents[life.guardian].present))
      w.vacateGuardianship(id, life.guardian);
  return w;
}
World World::loadBackup(const std::filesystem::path &path) {
  auto backup = path;
  backup += ".bak";
  auto world = readSave(backup);
  world.recoveredSavePath = std::filesystem::absolute(path).lexically_normal();
  world.log("save.recovered");
  return world;
}
World World::load(const std::filesystem::path &path) {
  try {
    return readSave(path);
  } catch (const std::exception &) {
    auto backup = path;
    backup += ".bak";
    if (!std::filesystem::exists(backup))
      throw;
    return loadBackup(path);
  }
}
} // namespace mega
