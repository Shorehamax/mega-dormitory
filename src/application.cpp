#include "mega/assets.hpp"
#include "mega/audio.hpp"
#include "mega/camera.hpp"
#include "mega/preferences.hpp"
#include "mega/renderer.hpp"
#include "mega/runtime_paths.hpp"
#include "mega/ui.hpp"
#include "mega/world.hpp"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <future>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <tuple>
namespace mega {
static std::string number(std::int64_t n) {
  std::string s = std::to_string(n);
  for (int i = int(s.size()) - 3; i > 0; i -= 3)
    s.insert(i, ",");
  return s;
}
static std::string money(Money n) { return "¥" + number(n / 100); }
static std::string preciseMoney(Money n) {
  auto cents = std::abs(n % 100);
  return money(n) + "." + (cents < 10 ? "0" : "") + std::to_string(cents);
}
static std::string plotNumber(float n) {
  std::ostringstream out;
  out << std::setprecision(7) << n;
  return out.str();
}
static std::string timeLabel(double t) {
  auto seconds = std::int64_t(std::clamp(t, 0., 1e15));
  long long d = seconds / 86400 + 1;
  int h = int((seconds / 3600) % 24), m = int((seconds / 60) % 60);
  char s[48];
  std::snprintf(s, sizeof(s), "%03lld  /  %02d:%02d", d, h, m);
  return s;
}
static Color palette(int i) {
  static const unsigned colors[] = {0x607a87, 0xb5b4a5, 0xbd965c, 0x985e54,
                                    0x708b77, 0x80748c, 0xd9d1b9, 0x303d49};
  return hex(colors[std::clamp(i, 0, 7)]);
}
static Color cargoTint(const Item &item) {
  Color tint = hex(item.kind == ItemKind::Waste ? 0x354b42 : 0xa08357);
  float factor = .25f + .75f * std::clamp(item.durability, 0.f, 1.f);
  tint.r *= factor;
  tint.g *= factor;
  tint.b *= factor;
  return tint;
}
static const char *itemLabel(ItemKind kind) {
  switch (kind) {
  case ItemKind::Phone:
    return "item.phone";
  case ItemKind::Laptop:
    return "item.laptop";
  case ItemKind::Food:
    return "item.food";
  case ItemKind::Medicine:
    return "item.medicine";
  case ItemKind::Tools:
    return "item.tools";
  case ItemKind::Clothes:
    return "trade.clothes";
  case ItemKind::Handgun:
    return "item.handgun";
  case ItemKind::Ammunition:
    return "item.ammunition";
  case ItemKind::Extinguisher:
    return "item.extinguisher";
  case ItemKind::Fan:
    return "item.fan";
  case ItemKind::Tableware:
    return "item.tableware";
  case ItemKind::RiceCooker:
    return "item.ricecooker";
  default:
    return "trade.item";
  }
}
static const char *relationshipLabel(RelationshipStatus status) {
  switch (status) {
  case RelationshipStatus::Friend:
    return "social.friend";
  case RelationshipStatus::Rival:
    return "social.rival";
  case RelationshipStatus::Acquaintance:
    return "social.acquaintance";
  default:
    return "social.stranger";
  }
}
static const char *encounterLabel(EncounterKind kind) {
  switch (kind) {
  case EncounterKind::Greeting:
    return "social.greeting";
  case EncounterKind::Interests:
    return "social.interests";
  case EncounterKind::Work:
    return "social.work";
  case EncounterKind::Insult:
    return "social.insult";
  case EncounterKind::Apology:
    return "social.apology";
  case EncounterKind::Meal:
    return "social.meal";
  case EncounterKind::Trade:
    return "social.trade";
  case EncounterKind::Assault:
    return "social.assault";
  case EncounterKind::Theft:
    return "social.theft";
  case EncounterKind::Rescue:
    return "social.rescue";
  case EncounterKind::QueueCut:
    return "social.queue_cut";
  case EncounterKind::Eviction:
    return "security.eviction";
  }
  return "social.greeting";
}
static Color integrityColor(float integrity) {
  switch (structureCondition(integrity)) {
  case StructureCondition::Sound: return hex(0x64787a);
  case StructureCondition::Damaged: return hex(0xc79445);
  case StructureCondition::Unsafe:
  case StructureCondition::Failed: return hex(0xe36e49);
  }
  return hex(0x64787a);
}
static const char *integrityLabel(float integrity) {
  switch (structureCondition(integrity)) {
  case StructureCondition::Sound: return "structure.integrity_sound";
  case StructureCondition::Damaged: return "structure.integrity_damaged";
  case StructureCondition::Unsafe: return "structure.integrity_unsafe";
  case StructureCondition::Failed: return "structure.integrity_failed";
  }
  return "structure.integrity_sound";
}
static std::string hoursLabel(double start, double duration) {
  char b[48];
  int a = int(start * 60) % 1440, z = int((start + duration) * 60) % 1440;
  std::snprintf(b, sizeof(b), "%02d:%02d–%02d:%02d", a / 60, a % 60, z / 60, z % 60);
  return b;
}
class Application {
public:
  bool drawerOpen = false, menuKeyHeld = false, escapeHeld = false, viewKeyHeld = false;
  float drawerSlide = 0;
  struct SmokeMaskCache {
    Vec3 origin{};
    std::uint64_t geometry = ~std::uint64_t(0);
    std::array<std::uint32_t, 32> mask{};
  };
  std::map<std::pair<Id, int>, SmokeMaskCache> smokeMasks;
  int visibleFloors = 96;
  bool gpuSkinning = true;
  AudioEngine audio;
  Preferences preferences, observedPreferences;
  std::filesystem::path preferencesPath;
  bool persistPreferences = true, preferencesDirty = false, audioEnabled = true;
  double preferencesWriteAt = 0;
  std::map<Id, Vec3> audioPositions;
  struct PickupGesture {
    double began = 0;
    Id item = none;
    bool storage = false;
    Vec3 from{};
    std::uint64_t serial = 0;
  };
  std::map<Id, PickupGesture> pickupGestures;
  std::map<Id, double> deathGestures;
  std::map<Id, Vec3> itemPresentationPositions;
  std::vector<News> frameFeedback;
  std::uint64_t feedbackSerial = 0;
  unsigned pickupFrames = 0, bodyFrames = 0, audioFootstepFrames = 0;

  std::map<Id, double> audioAttacks;

  std::vector<SkinRequest> frameSkins;
  double sceneBuildSeconds = 0;
  int instanceFloor = -1, instanceRange = -1;
  bool instanceView = false, cutaway = true, instanceCutaway = true;
  double nextInstances = 0;
  bool interactHeld = false, helpHeld = false, helpOpen = false, punchHeld = false,
       fireHeld = false, surrenderHeld = false, shoveHeld = false;
  std::vector<Vertex> sceneGeometry;
  float observerHeight = 0;
  Vec3 cameraFocus{}, firstPersonOffset{0, 1.6f, 0};
  Id cameraResident = none;
  FirstPersonFollow firstPersonFollow;
  std::uint64_t viewFrame = 0, cameraUpdated = ~std::uint64_t(0);
  std::string floorWidth = "512", floorDepth = "512", lobbyWidth = "640", lobbyDepth = "640";
  float networkScroll = 0, helpScroll = 0;
  int customCategory = 0, buildKind = 1, cheatStat = 0;
  bool familyPeopleOpen = false;
  int familyPeoplePage = 0;
  bool householdOpen = false, educationOpen = false, informationScreen = false,
       behaviorOpen = false, historyScreen = false;
  Id historyViewer = none, historyContact = none;
  int historyTab = 0, historyPage = 0, encounterPage = 0, decisionPage = 0, historyFilter = 0;
  std::string historySearch;
  double nextHistoryRefresh = 0;
  std::vector<Id> historyContacts;
  Id messageViewer = none, messageCacheActor = none, messageCacheContact = none,
     messageContact = none;
  std::size_t messageCacheCount = 0;
  std::vector<std::size_t> messageRows;
  int messagePage = 0;
  float messageContentHeight = 1600, behaviorAnchor = 0;
  std::string cheatValue = "100";
  bool savesOpen = false, savingSlots = false, savesWasPaused = false, savesEscapeHeld = false;
  int overwriteSlot = 0;
  double nextSlotScan = 0;
  std::array<SaveInfo, 8> saveCatalogue{};
  std::string saveDraft;
  bool importOpen = false, importSummary = false, importWasPaused = false;
  Mode importMode = Mode::Cheat;
  std::string browserPath;
  std::future<World> importing;
  bool emergencyScreen = false;
  bool securityScreen = false, storageScreen = false, estateScreen = false, estateWillOpen = false;
  std::string personalHeir = "-1";
  std::vector<Id> estateItemList;
  std::vector<Id> looseItemList;
  int looseItemFloor = -100;
  double nextLooseItems = 0;
  std::size_t looseItemCount = 0;
  Id estateListActor = none;
  double nextEstateList = 0;
  Id selectedStorage = none, selectedStorageFacility = none;
  int securityPage = 0;
  bool cheatOpen = false, companyScreen = false, companyConstruction = false;
  Id selectedCompany = none;
  int companyPage = 0, companyMarketPage = 0;
  bool companyMarket = false, companyEquity = false, capitalTerms = false, capitalPrimary = false;
  std::string shareUnits = "100", sharePrice = "10", acquisitionTarget = "0",
              acquisitionPrice = "500000", equityHeir = "-1";
  double nextCompanyStats = 0;
  Money reservedCompanyCash = 0;
  std::string companyName;
  Id lethalConfirm = none;
  std::string buildX = "54", buildZ = "0", buildStations = "1";
  struct FacilityDraft {
    Id actor, company;
    FacilityKind kind;
    int floor, stations;
    Vec3 site;
    ConstructionQuote quote;
  };
  std::optional<FacilityDraft> facilityDraft;
  struct HousingDraft {
    Id actor;
    HousingWorkKind kind;
    int floor;
    ConstructionQuote quote;
  };
  std::optional<HousingDraft> housingDraft;
  struct RepairDraft {
    Id actor, facility;
    ConstructionQuote quote;
  };
  std::optional<RepairDraft> repairDraft;
  bool structuralOpen = false, wallDoor = true;
  std::string wallAngle = "0", wallLength = "8", relocationCounter = "50000";
  std::string projectCounter = "50000";
  Id projectPropertyDraft = none;
  std::string projectBuyout, projectLeaseOffer, projectLeaseCounter = "50000";
  std::string doorWidth = "1.6", doorOffset = "0";
  std::string slabWidth = "8", slabDepth = "8";
  bool slabPlanning = false;
  std::string expansionWidth, expansionDepth;
  int expansionFloor = -1;
  std::optional<ConstructionQuote> surveyedExpansion;
  Id editingWall = none;
  std::string roadEndFloor = "2", roadLength = "24", driveX = "80", driveZ = "110",
              driveFloor = "2";
  Id selectedTeam = none;
  int constructionWorkPage = 0;
  bool constructionCrewScreen = false;
  std::string structuralTopUp = "0";
  std::optional<std::pair<CrewContractKind, Id>> constructionTopUp;
  std::string constructionTopUpAmount = "0";
  Id inspectedStructure = none;
  int structurePlanPage = 0, structureImpactPage = 0;
  bool showStructureImpact = true;
  enum class ImpactFilter { All, Property, Contents, Access };
  ImpactFilter structureImpactFilter = ImpactFilter::All;
  std::map<Id, std::array<std::string, 3>> relocationInputs;
  std::map<Id, float> closetAnimation, curtainAnimation, lockerAnimation, characterHeading,
      walkBlend;
  struct PoseTransition {
    CharacterPose previous = CharacterPose::Idle, current = CharacterPose::Idle;
    float blend = 1;
  };
  std::map<Id, PoseTransition> characterPoses;
  float sceneDelta = .016f;
  GLFWwindow *window;
  Locale locale;
  Font font;
  UI ui;
  AssetLibrary assets;
  Vec3 cameraEye{};
  std::unique_ptr<Renderer> renderer;
  std::unique_ptr<World> world;
  std::future<World> generation;
  Config config;
  bool menu = true, paused = false, phone = false, firstPerson = false, mouseLocked = false,
       previousMouse = false, exitConfirm = false;
  int tab = 0, networkTab = 0, currentFloor = 0, slot = 1;
  Id selected = 0, video = none, customVehicle = none, office = none;
  std::vector<int> program;
  std::vector<int> assignments{-1, -1, -1, -1};
  float speed = 1, orbit = .65f, distance = 44, pitch = .25f, playerYaw = 0, playerPitch = 0;
  Body body;
  double oldMx = 0, oldMy = 0, observerMouseX = 0, observerMouseY = 0;
  bool observerDragging = false;
  float scrollOffset = 0;
  std::string toast, floors = "2000", population = "100000", seed = "20261018", capacity = "0.45",
                     day = "30", wealth = "80000", recipient = "2", message, inspectId = "1";
  double toastUntil = 0;
  std::vector<int> clips{4, 2, 0, 5, 1, 3};
  std::filesystem::path saveRoot;
  float cachedHappiness = .5f;
  std::size_t cachedLiving = 0, cachedQueued = 0;
  double nextStats = 0;
  bool acceptLiveInput = true;
  int keyState(int key) const { return acceptLiveInput ? glfwGetKey(window, key) : GLFW_RELEASE; }
  int mouseState(int button) const {
    return acceptLiveInput ? glfwGetMouseButton(window, button) : GLFW_RELEASE;
  }
  Application(GLFWwindow *w, const RuntimePaths &paths, bool loadPrefs = true, bool persist = true,
              bool sound = true, std::filesystem::path customPrefs = {})
      : window(w), locale(paths.assets / "locales"),
        font(paths.assets / "fonts/NotoSansCJK-Regular.ttc", locale.charset()), ui(font),
        saveRoot(paths.saves) {
    preferencesPath = customPrefs.empty() ? paths.saves / "settings.json" : customPrefs;
    persistPreferences = persist;
    audioEnabled = sound;
    if (loadPrefs) {
      try {
        preferences = Preferences::load(preferencesPath);
      } catch (const std::exception &) {
        notify(t("preferences.error.load"));
      }
    }
    observedPreferences = preferences;
    locale.language = preferences.language;
    visibleFloors = preferences.visibleFloors;
    gpuSkinning = preferences.gpuSkinning;
    cutaway = preferences.cutaway;
    audio.configure(preferences.audio);
    if (audioEnabled)
      audio.start();
    assets.loadDormitory(paths.assets / "models");
    renderer = std::make_unique<Renderer>(w, paths.shaders, font.atlas, font.atlasSize);
    font.dirty = false;
    renderer->uploadMaterials(assets.textures, AssetLibrary::atlasSize);
    for (const char *name :
         {"resident_Male", "resident_Female", "resident_Male_lod", "resident_Female_lod"})
      renderer->addSkinMesh(name, assets.skinGeometry(name));
    for (auto &pixels : assets.textures) {
      pixels.clear();
      pixels.shrink_to_fit();
    }
    glfwSetWindowUserPointer(w, this);
    glfwSetCharCallback(w, [](GLFWwindow *w, unsigned cp) {
      auto *app = static_cast<Application *>(glfwGetWindowUserPointer(w));
      if (app->acceptLiveInput)
        app->ui.charEvent(cp);
    });
    glfwSetKeyCallback(w, [](GLFWwindow *w, int key, int, int action, int) {
      auto *app = static_cast<Application *>(glfwGetWindowUserPointer(w));
      if (app->acceptLiveInput && (action == GLFW_PRESS || action == GLFW_REPEAT))
        app->ui.keyEvent(key);
    });
    glfwSetScrollCallback(w, [](GLFWwindow *w, double, double y) {
      auto *app = static_cast<Application *>(glfwGetWindowUserPointer(w));
      if (app->acceptLiveInput)
        app->ui.scroll += y;
    });
  }
  ~Application() {
    audio.stop();
    if (persistPreferences && preferencesDirty) {
      try {
        preferences.save(preferencesPath);
      } catch (const std::exception &) {
        std::cerr << "preferences.error.save\n";
      }
    }
  }
  void syncPreferences() {
    preferences.language = locale.language;
    preferences.visibleFloors = visibleFloors;
    preferences.gpuSkinning = gpuSkinning;
    preferences.cutaway = cutaway;
    preferences.normalize();
    auto effective = preferences.audio;
    if (effective.muteUnfocused && !glfwGetWindowAttrib(window, GLFW_FOCUSED))
      effective.muted = true;
    audio.configure(effective);
    if (!(preferences == observedPreferences)) {
      observedPreferences = preferences;
      preferencesDirty = true;
      preferencesWriteAt = glfwGetTime() + .4;
    }
    if (persistPreferences && preferencesDirty && glfwGetTime() >= preferencesWriteAt) {
      preferencesDirty = false;
      try {
        preferences.save(preferencesPath);
      } catch (const std::exception &) {
        notify(t("preferences.error.save"));
      }
    }
  }
  void updateFeedback() {
    frameFeedback.clear();
    if (!world || menu)
      return;
    auto &w = *world;
    for (auto it = w.news.rbegin(); it != w.news.rend(); ++it) {
      if (it->serial == 0 || it->serial <= feedbackSerial)
        continue;
      if (it->time <
          w.time - std::max(60.0, (1440 / w.config.dayMinutes) * std::max(1.f, speed) * .3))
        continue;
      if (frameFeedback.size() < 256)
        frameFeedback.push_back(*it);
      if (it->key == "resident.died" && it->subject >= 0)
        deathGestures[it->subject] = glfwGetTime();
      if ((it->key == "estate.collected" || it->key == "storage.collected") && it->subject >= 0 &&
          it->other >= 0 && std::size_t(it->other) < w.items.size()) {
        auto found = pickupGestures.find(it->subject);
        if (found != pickupGestures.end() && found->second.serial > it->serial)
          continue;
        bool storage = it->key == "storage.collected";
        Vec3 from = itemPresentationPositions.contains(it->other)
                        ? itemPresentationPositions[it->other]
                        : w.position(it->subject) + Vec3{0, storage ? .9f : .05f, -.4f};
        pickupGestures[it->subject] = {glfwGetTime(), it->other, storage, from, it->serial};
      }
    }
    feedbackSerial = w.newsSequence;
    std::erase_if(pickupGestures,
                  [&](const auto &g) { return glfwGetTime() - g.second.began > .8; });
    std::erase_if(deathGestures, [&](const auto &g) { return glfwGetTime() - g.second > 1; });
  }
  void updateAudio() {
    if (!audioEnabled || !audio.available()) {
      return;
    }
    AudioScene scene;
    scene.listener = cameraEye;
    scene.right = firstPerson ? Vec3{std::cos(playerYaw), 0, std::sin(playerYaw)}
                              : Vec3{std::cos(orbit), 0, -std::sin(orbit)};
    scene.playing =
        world && !menu && !paused && !helpOpen && !savesOpen && !importOpen && !world->gameOver;
    if (!world || menu) {
      audio.scene(scene);
      audioPositions.clear();
      return;
    }
    auto &w = *world;
    scene.sources.push_back({1, Sound::Air, cameraEye, .4f, 2});
    for (const auto &f : w.facilities) {
      float distance = length(f.pos - cameraEye);
      if (f.demolished || distance > 24 || !f.open || !w.operational(f.id))
        continue;
      bool usingNow = std::any_of(f.serving.begin(), f.serving.end(), [&](const Service &s) {
        return s.until >= w.time && w.residents[s.resident].activity == Activity::Using;
      });
      Sound sound = Sound::Machine;
      float gain = .35f;
      if (f.kind == FacilityKind::Shower || f.kind == FacilityKind::Washbasin ||
          f.kind == FacilityKind::Water) {
        if (!usingNow)
          continue;
        sound = Sound::Water;
        gain = .45f;
      } else if (f.kind == FacilityKind::Laundry) {
        if (!usingNow)
          continue;
        gain = .6f;
      } else if (f.kind != FacilityKind::Workshop && f.kind != FacilityKind::Food &&
                 f.kind != FacilityKind::Cafe)
        continue;
      if (!w.lineOfSight(cameraEye, f.pos + Vec3{0, .9f, 0}))
        gain *= .15f;
      scene.sources.push_back(
          {(2ull << 56) | std::uint64_t(f.id), sound, f.pos + Vec3{0, .9f, 0}, gain, 2});
    }
    for (const auto &fire : w.fires)
      if (!fire.out && fire.heat > .05f) {
        Vec3 p = w.facilities[fire.facility].pos;
        if (length(p - cameraEye) < 30)
          scene.sources.push_back(
              {(3ull << 56) | std::uint64_t(fire.id), Sound::Fire, p, std::min(.8f, fire.heat), 2});
      }
    for (const auto &lift : w.lifts)
      if (lift.moving) {
        Vec3 p = w.liftDoor(0);
        p.y = lift.y;
        if (length(p - cameraEye) < 25)
          scene.sources.push_back(
              {(4ull << 56) | std::uint64_t(lift.id), Sound::Motor, p, .45f, 2});
      }
    for (const auto &vehicle : w.vehicles)
      if (std::abs(vehicle.speed) > .1f && vehicle.kind != VehicleKind::Bicycle &&
          length(vehicle.pos - cameraEye) < 28)
        scene.sources.push_back({(5ull << 56) | std::uint64_t(vehicle.id), Sound::Motor,
                                 vehicle.pos, .6f, std::clamp(std::abs(vehicle.speed), .5f, 8.f)});
    std::vector<std::pair<float, SoundSource>> steps;
    std::map<Id, Vec3> positions;
    auto residentSound = [&](Id id) {
      const auto &r = w.residents[id];
      Vec3 p = w.position(id);
      if (!r.alive || !r.present || r.vehicle != none || r.ambulance != none || r.lift != none ||
          r.carriedBy != none || length(p - cameraEye) > 16)
        return;
      positions[id] = p;
      auto previous = audioPositions.find(id);
      if (previous != audioPositions.end() && r.activity != Activity::Sleeping &&
          !w.looseBodies.contains(id)) {
        Vec3 d = p - previous->second;
        float moved = length(d);
        if (moved > .012f && moved < 2) {
          bool ladder = w.climbing(id);
          float rate = std::clamp(moved / std::max(sceneDelta, .005f) / .85f, 1.5f, 4.f);
          float gain = w.lineOfSight(cameraEye, p + Vec3{0, .7f, 0}) ? .9f : .1f;
          steps.push_back({length(p - cameraEye),
                           {(std::uint64_t(ladder ? 7 : 6) << 56) | std::uint64_t(id),
                            ladder ? Sound::Ladder : Sound::Step, p, gain, rate}});
        }
      }
      auto [attack, newAttack] = audioAttacks.try_emplace(id, r.nextHit);
      if (!newAttack && attack->second != r.nextHit && r.activity == Activity::Fighting &&
          scene.playing && !(r.lethalThreat && w.hasGun(id))) {
        audio.play(Sound::Hit, 1 / (1 + length(p - cameraEye) * length(p - cameraEye) * .1f));
      }
      attack->second = r.nextHit;
    };
    for (Id id : w.nearbyResidents)
      residentSound(id);
    if (!positions.contains(selected))
      residentSound(selected);
    audioPositions = std::move(positions);
    std::erase_if(audioAttacks,
                  [&](const auto &entry) { return !audioPositions.contains(entry.first); });
    std::sort(steps.begin(), steps.end(),
              [](const auto &a, const auto &b) { return a.first < b.first; });
    if (!steps.empty())
      ++audioFootstepFrames;
    for (std::size_t i = 0; i < std::min<std::size_t>(8, steps.size()); ++i)
      scene.sources.push_back(steps[i].second);
    std::sort(scene.sources.begin(), scene.sources.end(), [&](const auto &a, const auto &b) {
      return length(a.position - cameraEye) < length(b.position - cameraEye);
    });
    if (scene.sources.size() > 32)
      scene.sources.resize(32);
    int played = 0;
    for (const auto &entry : frameFeedback) {
      if (played >= 8 || entry.subject < 0 || std::size_t(entry.subject) >= w.residents.size())
        continue;
      Vec3 p = w.position(entry.subject);
      float d = length(p - cameraEye);
      if (d > 20 || !w.lineOfSight(cameraEye, p + Vec3{0, .8f, 0}))
        continue;
      if (entry.key == "estate.collected" || entry.key == "storage.collected" ||
          entry.key == "delivery.completed") {
        audio.play(Sound::Pickup, 1 / (1 + d * d * .08f));
        ++played;
      } else if (entry.key == "combat.shot" && scene.playing) {
        audio.play(Sound::Shot, 1 / (1 + d * d * .04f));
        ++played;
      }
    }
    audio.scene(scene);
  }
  std::string t(const std::string &key) { return locale(key); }
  void notify(const std::string &s) {
    toast = s;
    toastUntil = glfwGetTime() + 6;
  }
  template <class F> void act(F fn) {
    try {
      fn();
    } catch (const std::exception &e) {
      audio.play(Sound::Error, .6f);
      notify(t(e.what()));
    }
  }
  std::filesystem::path savePath(int which = 0) {
    return saveRoot / ("slot-" + std::to_string(which > 0 ? which : slot) + ".mdsave");
  }
  void refreshSaveCatalogue(bool force = false) {
    if (!force && glfwGetTime() < nextSlotScan)
      return;
    for (int i = 0; i < 8; ++i)
      saveCatalogue[i] = World::inspectSave(savePath(i + 1));
    nextSlotScan = glfwGetTime() + 2;
  }
  void openSaves(bool writing) {
    savingSlots = writing && world && !menu;
    savesWasPaused = paused;
    paused = true;
    savesOpen = true;
    overwriteSlot = 0;
    saveDraft = world ? world->saveName : std::string{};
    mouseLocked = false;
    phone = false;
    helpOpen = false;
    ui.blur();
    glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    refreshSaveCatalogue(true);
  }
  void closeSaves() {
    savesOpen = false;
    paused = savesWasPaused;
    overwriteSlot = 0;
    ui.blur();
  }
  void saveBrowser() {
    refreshSaveCatalogue();
    float width = std::min(800.f, float(ui.width) - 48),
          height = std::min(740.f, float(ui.height) - 48);
    float x = (ui.width - width) / 2, y = (ui.height - height) / 2;
    ui.enabled = true;
    ui.fill({0, 0, float(ui.width), float(ui.height)}, hex(0x080d14, .86f));
    ui.fill({x, y, width, height}, hex(0x171f28), 12);
    ui.text(x + 24, y + 22, t(savingSlots ? "save.browser_save" : "save.browser_load"), 25,
            hex(0xe6eadf));
    if (ui.button("closeSaveBrowser", {x + width - 56, y + 16, 32, 32}, "×")) {
      closeSaves();
      return;
    }
    if (savingSlots) {
      ui.text(x + 24, y + 70, t("save.name"), 14, hex(0xb1c2bd));
      ui.input("worldSaveName", {x + 144, y + 58, width - 168, 34}, saveDraft);
    } else {
      ui.wrap(x + 24, y + 66, width - 48, t("save.browser_help"), 13, hex(0x9db0b4));
    }
    float rowHeight = std::min(54.f, (height - 235) / 8);
    for (int i = 0; i < 8; ++i) {
      const auto &info = saveCatalogue[i];
      float ry = y + 110 + i * rowHeight;
      Rect row{x + 22, ry, width - 44, rowHeight - 5};
      if (ui.button("savedSlot" + std::to_string(i), row, "", false, slot == i + 1)) {
        slot = i + 1;
        overwriteSlot = 0;
        ui.blur();
      }
      ui.text(row.x + 12, ry + 10, std::to_string(i + 1), 17, hex(0xa5cbb9));
      auto name = !info.available     ? t("save.empty")
                  : info.name.empty() ? t("save.untitled")
                                      : info.name;
      Rect previous = ui.clipRect();
      ui.clip({row.x + 48, ry + 2, row.w - 62, row.h - 3});
      ui.text(row.x + 50, ry + 5, name, 14, hex(info.available ? 0xdde5df : 0x8b9a9e));
      std::string detail;
      if (info.metadata) {
        detail = t(info.mode == Mode::Survival  ? "mode.survival"
                   : info.mode == Mode::Manager ? "mode.manager"
                                                : "mode.cheat") +
                 " · " + timeLabel(info.time) + " · " + t("hud.population") + " " +
                 number(info.population);
      } else if (info.available)
        detail = t("save.legacy_info");
      if (info.backup && info.available)
        detail = t("save.backup") + " · " + detail;
      ui.text(row.x + 50, ry + 25, detail, 11, hex(0x93aaa3));
      ui.clip(previous);
    }
    float foot = y + height - 112;
    if (savingSlots) {
      auto &info = saveCatalogue[slot - 1];
      bool confirm = info.available && overwriteSlot != slot;
      ui.wrap(x + 24, foot, width - 48,
              t(info.available ? "save.overwrite_help" : "save.name_help"), 13, hex(0xc5b999));
      if (ui.button("writeSelectedSlot", {x + 24, y + height - 58, width - 48, 36},
                    t(confirm ? "save.confirm_overwrite" : "nav.save"), true)) {
        if (confirm) {
          overwriteSlot = slot;
          return;
        }
        act([&] {
          auto previous = world->saveName;
          try {
            world->saveName = saveDraft;
            world->save(savePath());
          } catch (...) {
            world->saveName = std::move(previous);
            throw;
          }
          refreshSaveCatalogue(true);
          closeSaves();
          notify(t("save.saved"));
        });
      }
    } else {
      if (ui.button("openBrowserImporter", {x + 24, y + height - 162, width - 48, 32},
                    t("import.title"))) {
        openImporter();
        return;
      }
      const auto &info = saveCatalogue[slot - 1];
      auto backup = savePath();
      backup += ".bak";
      std::error_code error;
      bool hasBackup = std::filesystem::is_regular_file(backup, error);
      ui.wrap(x + 24, foot, width - 48, t("save.backup_help"), 13, hex(0x9fb1b1));
      ui.enabled = info.available;
      if (ui.button("readSelectedSlot", {x + 24, y + height - 58, (width - 56) / 2, 36},
                    t("nav.load"), true)) {
        act([&] {
          auto loaded = World::load(savePath());
          savesOpen = false;
          setWorld(std::move(loaded));
        });
        return;
      }
      ui.enabled = hasBackup;
      if (ui.button("readSelectedBackup",
                    {x + 32 + (width - 56) / 2, y + height - 58, (width - 56) / 2, 36},
                    t("save.load_backup"))) {
        act([&] {
          auto loaded = World::loadBackup(savePath());
          savesOpen = false;
          setWorld(std::move(loaded));
        });
        return;
      }
      ui.enabled = true;
    }
  }
  void openImporter() {
    if (savesOpen)
      closeSaves();
    importWasPaused = paused;
    paused = true;
    importOpen = true;
    importSummary = false;
    helpOpen = phone = false;
    mouseLocked = false;
    glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    ui.blur();
  }
  void closeImporter() {
    if (importing.valid())
      return;
    importOpen = false;
    paused = importSummary ? true : importWasPaused;
    ui.blur();
  }
  void importPanel() {
    const bool busy = importing.valid();
    float width = std::min(900.f, float(ui.width) - 48),
          height = std::min(780.f, float(ui.height) - 48);
    float x = (ui.width - width) / 2, y = (ui.height - height) / 2;
    ui.enabled = true;
    ui.clip({0, 0, float(ui.width), float(ui.height)});
    ui.fill({0, 0, float(ui.width), float(ui.height)}, hex(0x080d14, .9f));
    ui.fill({x, y, width, height}, hex(0x171f28), 12);
    ui.text(x + 24, y + 24, t(importSummary ? "import.summary" : "import.title"), 25,
            hex(0xe6eadf));
    ui.enabled = !busy;
    if (ui.button("closeImporter", {x + width - 56, y + 16, 32, 32}, "×")) {
      closeImporter();
      return;
    }
    if (importSummary) {
      float at = ui.wrap(x + 24, y + 80, width - 48, t("import.ready"), 15, hex(0xa5cbb9)) + 20;
      for (auto key : {"residents", "homes", "items", "services", "restarted", "funds",
                       "outsideFunds", "infrastructure"}) {
        ui.text(x + 28, at, t(std::string("import.") + key), 14, hex(0x9fb5b0));
        auto value = world->importReport.at(key);
        std::string text = std::string(key) == "funds" || std::string(key) == "outsideFunds"
                               ? money(value)
                               : number(value);
        ui.text(x + width - 245, at, text, 16, hex(0xe2e8df));
        at += 32;
      }
      at = ui.wrap(x + 24, at + 14, width - 48, t("import.changed"), 14, hex(0xc7ba9e)) + 18;
      ui.wrap(x + 24, at, width - 48, t("import.archived"), 14, hex(0x99acae));
      if (ui.button("saveImportedWorld", {x + 24, y + height - 104, width - 48, 36},
                    t("save.browser_save"), true)) {
        importOpen = false;
        openSaves(true);
        return;
      }
      if (ui.button("continueImportedWorld", {x + 24, y + height - 58, width - 48, 34},
                    t("action.play"))) {
        importOpen = false;
        paused = false;
      }
      return;
    }
    float at = ui.wrap(x + 24, y + 80, width - 48, t("import.desc"), 15, hex(0xa5b8b7)) + 26;
    ui.text(x + 24, at, t("import.path"), 14, hex(0xb2c6bb));
    at += 25;
    ui.input("browserExportPath", {x + 24, at, width - 48, 40}, browserPath);
    at += 62;
    for (int i = 0; i < 3; ++i) {
      auto mode = Mode(i);
      float card = (width - 64) / 3;
      if (ui.button("importMode" + std::to_string(i), {x + 24 + i * (card + 8), at, card, 38},
                    t(i == 0   ? "mode.survival"
                      : i == 1 ? "mode.manager"
                               : "mode.cheat"),
                    false, importMode == mode))
        importMode = mode;
    }
    at = ui.wrap(x + 24, at + 64, width - 48, t("import.warning"), 15, hex(0xd1b689)) + 24;
    at = ui.wrap(x + 24, at, width - 48, t("import.changed"), 14, hex(0xa5b7b3)) + 20;
    ui.wrap(x + 24, at, width - 48, t("import.archived"), 14, hex(0x99acae));
    ui.enabled = !busy && !browserPath.empty();
    if (ui.button("convertBrowserExport", {x + 24, y + height - 62, width - 48, 38},
                  t(busy ? "import.busy" : "import.convert"), true)) {
      importing = std::async(std::launch::async, [path = browserPath, mode = importMode] {
        return World::importBrowser(std::filesystem::path(path), mode);
      });
      ui.blur();
    }
    ui.enabled = true;
    if (importing.valid() &&
        importing.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
      act([&] {
        auto imported = importing.get();
        setWorld(std::move(imported));
        importOpen = importSummary = true;
        helpOpen = false;
        paused = true;
      });
  }
  void setWorld(World &&w) {
    world = std::make_unique<World>(std::move(w));
    inspectedStructure = none;
    structurePlanPage = structureImpactPage = 0;
    facilityDraft.reset();
    housingDraft.reset();
    repairDraft.reset();
    constructionTopUp.reset();
    projectPropertyDraft = none;
    constructionWorkPage = 0;
    constructionCrewScreen = false;
    audioPositions.clear();
    smokeMasks.clear();
    feedbackSerial = world->newsSequence;
    frameFeedback.clear();
    pickupGestures.clear();
    deathGestures.clear();
    itemPresentationPositions.clear();
    audioAttacks.clear();
    audio.reset();
    selected = world->player;
    savesOpen = importOpen = importSummary = false;
    looseItemList.clear();
    looseItemFloor = -100;
    nextLooseItems = 0;
    looseItemCount = 0;
    estateWillOpen = false;
    estateItemList.clear();
    estateListActor = none;
    nextEstateList = 0;
    informationScreen = behaviorOpen = historyScreen = false;
    familyPeopleOpen = false;
    familyPeoplePage = 0;
    editingWall = none;
    slabPlanning = false;
    expansionFloor = -1;
    surveyedExpansion.reset();
    historyViewer = historyContact = messageViewer = messageCacheActor = messageCacheContact =
        messageContact = none;
    historyContacts.clear();
    messageRows.clear();
    historySearch.clear();
    historyPage = encounterPage = decisionPage = messagePage = historyFilter = historyTab = 0;
    nextHistoryRefresh = 0;
    messageCacheCount = 0;
    estateScreen = storageScreen = educationOpen = securityScreen = emergencyScreen =
        companyScreen = companyConstruction = cheatOpen = false;
    securityPage = 0;
    selectedCompany = video = office = customVehicle = lethalConfirm = none;
    companyPage = companyMarketPage = 0;
    companyMarket = companyEquity = capitalTerms = false;
    nextCompanyStats = 0;
    scrollOffset = networkScroll = helpScroll = 0;
    tab = networkTab = 0;
    program.clear();
    assignments.assign(4, -1);
    characterHeading.clear();
    walkBlend.clear();
    characterPoses.clear();
    closetAnimation.clear();
    curtainAnimation.clear();
    lockerAnimation.clear();
    mouseLocked = false;
    glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    currentFloor = int(world->position(selected).y / 3);
    observerHeight = 0;
    body.position = world->position(selected);
    helpOpen = true;
    cameraFocus = {0, 0, world->config.layoutVersion == 1 ? 0 : world->layout(0).halfDepth() - 50};
    menu = false;
    drawerOpen = false;
    drawerSlide = 0;
    phone = false;
    firstPerson = false;
    paused = true;
    if (world->config.mode == Mode::Survival)
      setFirstPerson(true);
    nextStats = 0;
    nextInstances = 0;
    instanceFloor = -1;
    cutaway = world->config.mode != Mode::Manager;
    ui.blur();
  }
  void header() {
    float width = float(ui.width);
    ui.fill({0, 0, width, 70}, hex(0x111d22, .98f));
    ui.fill({24, 20, 29, 30}, hex(0xa5cbb9), 4);
    for (int x = 0; x < 3; ++x)
      for (int y = 0; y < 3; ++y)
        ui.fill({30.f + x * 6, 26.f + y * 6, 3, 3}, hex(0x18262b));
    ui.text(68, 17, t("brand"), 22, hex(0xf0ece3));
    ui.text(69, 43, t("subtitle"), 12, hex(0x82999c));
    float x = width - 204;
    for (auto lang : {"en", "fr", "zh"}) {
      if (ui.button(std::string("lang.") + lang, {x, 22, 54, 28},
                    std::string(lang) == "zh"   ? "中文"
                    : std::string(lang) == "fr" ? "FR"
                                                : "EN",
                    false, locale.language == lang))
        locale.language = lang;
      x += 60;
    }
    ui.line(0, 69, width, 69, hex(0x34464b));
  }
  void newWorld() {
    float w = float(ui.width), h = float(ui.height);
    ui.fill({0, 70, w, h - 70}, hex(0x101c22, .94f));
    float left = std::max(32.f, (w - 1200) / 2), right = left + 530;
    ui.text(left, 130, t("new.world"), 12, hex(0xa5cbb9));
    ui.wrap(left, 170, 470, t("new.title"), 42, hex(0xf0ece3));
    float rulesY = std::max(370.f, ui.wrap(left, 300, 430, t("new.intro"), 19, hex(0x98abae)) + 18);
    if (ui.button("newAccidents", {left, rulesY, 350, 34},
                  t("fire.accidents") + " · " + std::to_string(int(config.accidentRate)) + "×"))
      config.accidentRate = config.accidentRate == 0 ? 1 : config.accidentRate == 1 ? 3 : 0;
    if (ui.button("newFertility", {left, rulesY + 42, 350, 34},
                  t("family.fertility") + " · " + std::to_string(int(config.fertility)) + "×"))
      config.fertility = config.fertility == 0   ? 1
                         : config.fertility == 1 ? 3
                         : config.fertility == 3 ? 10
                                                 : 0;
    for (int i = 0; i < 3; ++i) {
      std::string key = i == 0 ? "survival" : i == 1 ? "manager" : "cheat";
      float y = rulesY + 90 + i * 72;
      if (ui.button("mode" + key, {left, y, 440, 60},
                    t("mode." + key) + "  ·  " + t("mode." + key + ".desc"), false,
                    int(config.mode) == i))
        config.mode = Mode(i);
    }
    ui.fill({right, 110, w - right - 40, h - 160}, hex(0x18282e), 12);
    float x = right + 28, y = 145, column = (w - right - 96) / 2;
    auto field = [&](const char *key, std::string &value, int col) {
      float fx = x + col * (column + 20);
      ui.text(fx, y, t(key), 14, hex(0x9eb0b1));
      ui.input(key, {fx, y + 23, column, 40}, value, true);
    };
    field("new.floors", floors, 0);
    field("new.population", population, 1);
    y += 82;
    field("new.seed", seed, 0);
    field("new.day", day, 1);
    y += 82;
    field("new.scarcity", capacity, 0);
    field("new.wealth", wealth, 1);
    y += 82;
    field("new.floor_width", floorWidth, 0);
    field("new.floor_depth", floorDepth, 1);
    y += 82;
    field("new.lobby_width", lobbyWidth, 0);
    field("new.lobby_depth", lobbyDepth, 1);
    y += 84;
    ui.text(x, y, t("new.harsh"), 13, hex(0xa5cbb9));
    ui.wrap(x, y + 30, w - right - 94, t("new.capacity"), 16, hex(0x98abae));
    bool busy = generation.valid();
    if (ui.button("create", {x, h - 156, w - right - 96, 48},
                  t(busy ? "new.generating" : "new.begin"), true) &&
        !busy)
      act([&] {
        config.floorWidth = std::stoi(floorWidth);
        config.floorDepth = std::stoi(floorDepth);
        config.lobbyWidth = std::stoi(lobbyWidth);
        config.lobbyDepth = std::stoi(lobbyDepth);
        config.floors = std::stoi(floors);
        config.population = std::stoi(population);
        config.seed = std::stoull(seed);
        config.dayMinutes = std::stod(day);
        config.scarcity = std::stof(capacity);
        config.startingCash = std::stoll(wealth);
        config.validate();
        generation =
            std::async(std::launch::async, [cfg = config] { return World::generate(cfg); });
      });
    bool enabled = ui.enabled;
    ui.enabled = enabled && !busy;
    if (ui.button("menuLoad", {x, h - 98, w - right - 96, 34}, t("new.load")))
      openSaves(false);
    ui.enabled = enabled;
    ui.text(left, h - 50, t("status.early"), 11, hex(0x738b91));
    if (generation.valid() &&
        generation.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
      act([&] { setWorld(generation.get()); });
  }
  void update(float dt) {
    if (!world || menu || world->gameOver)
      return;
    auto &w = *world;
    bool menuKey = keyState(GLFW_KEY_TAB) == GLFW_PRESS;
    bool escapeKey = keyState(GLFW_KEY_ESCAPE) == GLFW_PRESS;
    if (!ui.typing() && ((menuKey && !menuKeyHeld) || (escapeKey && !escapeHeld))) {
      if (escapeKey && phone)
        phone = false;
      else if (escapeKey && helpOpen)
        helpOpen = false;
      else
        drawerOpen = !drawerOpen;
      mouseLocked = false;
      glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    }
    menuKeyHeld = menuKey;
    escapeHeld = escapeKey;
    bool helpKey = keyState(GLFW_KEY_H) == GLFW_PRESS;
    if (helpKey && !helpHeld && !ui.typing()) {
      helpOpen = !helpOpen;
      if (helpOpen)
        phone = false;
      mouseLocked = false;
      glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    }
    helpHeld = helpKey;
    bool viewKey = keyState(GLFW_KEY_V) == GLFW_PRESS;
    if (viewKey && !viewKeyHeld && !ui.typing() && !phone && !helpOpen && !drawerOpen)
      setFirstPerson(!firstPerson);
    viewKeyHeld = viewKey;
    // The simulation owns momentum. Only an actively driven body skips event integration.
    const auto &controlled = w.residents[selected];
    bool movingInput = keyState(GLFW_KEY_W) || keyState(GLFW_KEY_A) || keyState(GLFW_KEY_S) ||
                       keyState(GLFW_KEY_D);
    bool canControl = selected == w.player || w.config.mode == Mode::Cheat;
    w.vehicleController = firstPerson && canControl && !phone && !helpOpen && !drawerOpen &&
                                  !paused && controlled.vehicle != none &&
                                  (movingInput || !w.vehicleJourneys.contains(controlled.vehicle))
                              ? controlled.vehicle
                              : none;
    w.physicsController =
        firstPerson && canControl && !paused && !phone && !helpOpen && !drawerOpen &&
                !ui.typing() && w.canControlBody(selected) &&
                (movingInput || (controlled.activity == Activity::Idle && w.canStepBody(selected)))
            ? selected
            : none;
    w.focus(firstPerson ? int(std::max(0.f, w.position(selected).y) / 3) : currentFloor);
    if (!paused && !w.gameOver && !helpOpen) {
      double elapsed = std::min(dt, .1f) * (1440 / w.config.dayMinutes) * speed;
      w.moveCrowd(elapsed);
      w.advance(elapsed, 6000);
    }
    if (glfwGetTime() > nextStats) {
      cachedHappiness = w.happiness();
      cachedLiving = w.living();
      cachedQueued = 0;
      for (auto &f : w.facilities)
        cachedQueued += f.queue.size();
      nextStats = glfwGetTime() + 1;
    }
    bool interact = keyState(GLFW_KEY_E) == GLFW_PRESS;
    if (firstPerson && canControl && !phone && !ui.typing() && !helpOpen && !drawerOpen &&
        w.residents[selected].alive && w.residents[selected].present && !w.gameOver) {
      double mx, my;
      glfwGetCursorPos(window, &mx, &my);
      if (mouseLocked) {
        playerYaw += float(mx - oldMx) * preferences.sensitivity;
        playerPitch =
            std::clamp(playerPitch - float(my - oldMy) * preferences.sensitivity, -1.35f, 1.35f);
      }
      oldMx = mx;
      oldMy = my;
      auto &r = w.residents[selected];
      bool punch = keyState(GLFW_KEY_F) == GLFW_PRESS,
           fire = mouseState(GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS,
           yield = keyState(GLFW_KEY_Q) == GLFW_PRESS, push = keyState(GLFW_KEY_G) == GLFW_PRESS;
      if (!paused && mouseLocked && r.lift == none && r.ambulance == none && r.carriedBy == none &&
          r.medicalDuty == none) {
        if (yield && !surrenderHeld)
          act([&] { w.surrender(selected); });
        if ((push && !shoveHeld) || (punch && !punchHeld) ||
            (fire && !fireHeld && w.hasGun(selected))) {
          float reach = push ? 1.8f : punch ? 2.5f : 35.f;
          Id target = none;
          float best = reach;
          Vec3 forward{std::sin(playerYaw) * std::cos(playerPitch), std::sin(playerPitch),
                       -std::cos(playerYaw) * std::cos(playerPitch)};
          Vec3 origin = w.position(selected) + Vec3{0, 1.35f, 0};
          for (auto &other : w.residents)
            if (other.id != selected && other.alive && other.present) {
              Vec3 delta = w.position(other.id) + Vec3{0, 1.25f, 0} - origin;
              float d = length(delta);
              if (d < best && dot(normalized(delta), forward) > ((push || punch) ? .6f : .994f) &&
                  w.lineOfSight(origin, origin + delta)) {
                target = other.id;
                best = d;
              }
            }
          if (target != none)
            act([&] {
              if (push)
                w.shove(selected, target);
              else if (punch)
                w.attack(selected, target, false);
              else
                w.shoot(selected, target);
            });
        }
      }
      shoveHeld = push;
      punchHeld = punch;
      fireHeld = fire;
      surrenderHeld = yield;
      if (interact && !interactHeld && r.lift == none && r.ambulance == none &&
          r.carriedBy == none && r.medicalDuty == none)
        activateInteraction();
      if (!paused && r.ladder >= 0) {
        float direction =
            float(keyState(GLFW_KEY_W) == GLFW_PRESS) - float(keyState(GLFW_KEY_S) == GLFW_PRESS);
        w.climb(selected, direction, dt);
        body.position = r.pos;
        body.velocity = {};
        body.grounded = false;
      } else if (!paused && r.vehicle != none) {
        float throttle =
            float(keyState(GLFW_KEY_W) == GLFW_PRESS) - float(keyState(GLFW_KEY_S) == GLFW_PRESS);
        float steer =
            float(keyState(GLFW_KEY_D) == GLFW_PRESS) - float(keyState(GLFW_KEY_A) == GLFW_PRESS);
        if (throttle != 0 || steer != 0 || !w.vehicleJourneys.contains(r.vehicle))
          act([&] { w.driveVehicle(selected, throttle, steer, std::min(dt, .05f)); });
        playerYaw = w.vehicles[r.vehicle].yaw;
      } else if (!paused && w.canControlBody(selected)) {
        Vec3 front{std::sin(playerYaw), 0, -std::cos(playerYaw)},
            right{std::cos(playerYaw), 0, std::sin(playerYaw)}, move{};
        if (keyState(GLFW_KEY_W))
          move = move + front;
        if (keyState(GLFW_KEY_S))
          move = move - front;
        if (keyState(GLFW_KEY_D))
          move = move + right;
        if (keyState(GLFW_KEY_A))
          move = move - right;
        act([&] {
          Vec3 before = w.position(selected);
          bool running = keyState(GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS;
          auto result =
              w.stepControlledBody(selected, normalized(move) * w.walkingSpeed(selected, running),
                                   std::min(dt, .1f), keyState(GLFW_KEY_SPACE) == GLFW_PRESS);
          if (result) {
            body = *result;
            if (length(body.position - before) > .01f && body.grounded)
              w.exercise(selected, dt * (1440 / w.config.dayMinutes), running ? 1.f : .2f);
          } else {
            w.physicsController = none;
          }
        });
      }
      currentFloor =
          std::clamp(int(std::max(0.f, w.position(selected).y) / 3), 0, w.config.floors - 1);
    }
    interactHeld = interact;
    if (keyState(GLFW_KEY_ESCAPE) == GLFW_PRESS && mouseLocked) {
      mouseLocked = false;
      glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    }
  }
  void stats() {
    auto &w = *world;
    float width = float(ui.width);
    ui.fill({0, 70, width, 88}, hex(0x132127, .97f));
    std::array<std::string, 5> labels = {t("status.day"), t("status.population"),
                                         t("status.happiness"), t("status.waiting"),
                                         t("status.cash")};
    std::array<std::string, 5> values = {
        timeLabel(w.time), number(cachedLiving), std::to_string(int(cachedHappiness * 100)) + "%",
        number(cachedQueued), money(w.accounts[w.residents[w.player].account].balance)};
    for (int i = 0; i < 5; ++i) {
      float x = 26 + i * (width - 52) / 5;
      ui.text(x, 86, labels[i], 11, hex(0x8ca2a5));
      ui.text(x, 112, values[i], 25, hex(i == 4 ? 0xa5cbb9 : 0xe0e6e2));
      if (i)
        ui.line(x - 16, 88, x - 16, 141, hex(0x2a3e44));
    }
    ui.line(0, 157, width, 157, hex(0x34464b));
  }
  void meter(float x, float y, float width, const std::string &label, float value, Color c) {
    value = std::clamp(value, 0.f, 1.f);
    ui.text(x, y, label, 13, hex(0xa6b6b7));
    ui.text(x + width - 36, y, std::to_string(int(value * 100)), 13, hex(0xd8e3df));
    ui.fill({x, y + 25, width, 4}, hex(0x2b3d42), 2);
    ui.fill({x, y + 25, width * value, 4}, c, 2);
  }
  float emergencyPanel(float x, float y, float width) {
    auto &w = *world;
    auto &r = w.residents[w.player];
    ui.text(x, y, t("fire.title"), 23, hex(0xf0d8b0));
    y += 37;
    if (ui.button("fireBack", {x, y, width, 31}, t("fire.back"))) {
      emergencyScreen = false;
      scrollOffset = 0;
    }
    y += 42;
    y = ui.wrap(x, y, width, t("fire.description"), 13, hex(0xb4bdc6)) + 14;
    y = ui.wrap(x, y, width, t("fire.vertical_help"), 12, hex(0x9dafb3)) + 15;
    for (const auto &shipment : w.freight) {
      const auto &item = w.items[shipment.item];
      if (shipment.lostQuantity <= 0 ||
          !(w.config.mode == Mode::Cheat || item.owner == r.account ||
            shipment.worker == w.player ||
            (w.player == w.dormOwner && item.owner == w.dormAccount) ||
            w.directsCompany(w.player, w.companyForAccount(item.owner))))
        continue;
      y = ui.wrap(x, y, width,
                  t("fire.cargo_receipt") + " #" + std::to_string(shipment.id + 1) + " · " +
                      (shipment.state == FreightState::Lost
                           ? t("fire.lost_cargo")
                           : std::to_string(shipment.remaining()) + " / " +
                                 std::to_string(shipment.quantity) + " " +
                                 t("fire.cargo_remaining")),
                  13, hex(0xe0b18e)) +
          12;
    }
    Id tool = w.extinguisher(w.player);
    if (tool != none) {
      ui.text(x, y,
              t("item.extinguisher") + " · " + std::to_string(int(w.items[tool].durability * 100)) +
                  "%",
              16, hex(0xa5cbb9));
      y += 30;
    }
    if (w.fireDangerAt(w.position(w.player)) > .01f) {
      if (ui.button("evacuateNow", {x, y, width, 35}, t("fire.evacuate"), true))
        act([&] {
          if (!w.evacuate(w.player))
            throw std::runtime_error(t("fire.no_escape"));
          paused = false;
        });
      y += 45;
    }
    if (w.fireSprays.contains(w.player)) {
      if (ui.button("stopSpray", {x, y, width, 32}, t("fire.stop")))
        w.stopExtinguish(w.player);
      y += 42;
    }
    Id station = w.nearest(w.player, FacilityKind::FireStation);
    if (station != none) {
      const auto &f = w.facilities[station];
      y = ui.wrap(x, y, width,
                  t("facility.fire_station") + " · " + t("status.floor") + " " +
                      std::to_string(f.floor + 1) + " · " + t("business.stock") + " " +
                      std::to_string(f.stock),
                  15, hex(0xc2d4cf)) +
          12;
      if (ui.button("fireStationWalk", {x, y, width, 31}, t("fire.to_station")))
        act([&] {
          w.travel(w.player, f.pos + Vec3{0, 0, -1.6f}, TaskKind::None, none);
          paused = false;
        });
      y += 40;
      if (r.role != Role::Firefighter) {
        if (ui.button("fireJob", {x, y, width, 31}, t("fire.join")))
          act([&] { w.chooseJob(w.player, Role::Firefighter, station); });
        y += 40;
      }
      if (w.near(w.player, f.pos, 3) && tool == none) {
        if (ui.button("fireEquipment", {x, y, width, 32}, t("fire.equipment")))
          act([&] { w.issueExtinguisher(w.player, station); });
        y += 43;
      }
    } else {
      y = ui.wrap(x, y, width, t("fire.no_station"), 13, hex(0xd4aa8b)) + 16;
    }
    for (const auto &[fid, id] : w.activeFires) {
      auto &fire = w.fires[id];
      auto &f = w.facilities[fid];
      ui.line(x, y, x + width, y, hex(0x4a4140));
      y += 18;
      y = ui.wrap(x, y, width,
                  t(facilityKey(f.kind)) + " · " + t("status.floor") + " " +
                      std::to_string(f.floor + 1),
                  17, hex(0xf0bf91)) +
          9;
      y = ui.wrap(x, y, width,
                  t(fire.contained ? "fire.contained" : "fire.burning") + " · " + t("fire.heat") +
                      " " + std::to_string(int(fire.heat * 100)) + "% · " + t("fire.smoke") + " " +
                      std::to_string(int(fire.smoke * 100)) + "%",
                  13, hex(0xcbbcaf)) +
          12;
      if (!fire.smokeLayers.empty()) {
        std::string floors;
        int most = fire.smokeLayers.begin()->first;
        for (const auto &[level, layer] : fire.smokeLayers) {
          if (!floors.empty())
            floors += ", ";
          floors += std::to_string(level + 1);
          if (layer.density > fire.smokeLayers.at(most).density)
            most = level;
        }
        y = ui.wrap(x, y, width,
                    t(fire.contained ? "fire.smoke_clearing" : "fire.upper_smoke") + " · " + floors,
                    13, hex(0xd8b798)) +
            12;
        if (w.config.mode != Mode::Survival) {
          if (ui.button("inspectSmoke" + std::to_string(id), {x, y, width, 32},
                        t("fire.inspect_smoke") + " · " + t("status.floor") + " " +
                            std::to_string(most + 1))) {
            setFirstPerson(false);
            currentFloor = most;
            cameraFocus = fire.smokeLayers.at(most).pos;
            observerHeight = 0;
            cutaway = true;
            distance = 14;
            nextInstances = 0;
          }
          y += 42;
        }
      }
      y = ui.wrap(x, y, width,
                  fire.worker == none
                      ? t("fire.no_crew")
                      : t("fire.crew") + " " + w.displayName(fire.worker, locale.language),
                  14, hex(0xa6bfb3)) +
          12;
      if (fire.escrow == none && !fire.contained) {
        if (ui.button("fundFire" + std::to_string(id), {x, y, width, 32},
                      t("fire.fund") + " · " + money(fire.budget)))
          act([&] {
            w.requestFireResponse(w.player, id);
            paused = false;
          });
        y += 41;
      }
      if (fire.worker == none && fire.escrow != none && r.role == Role::Firefighter &&
          !fire.contained) {
        if (ui.button("takeFire" + std::to_string(id), {x, y, width, 32}, t("fire.accept")))
          act([&] {
            w.assignFirefighter(w.player, id);
            paused = false;
          });
        y += 41;
      }
      if (!fire.contained) {
        if (ui.button("goFire" + std::to_string(id), {x, y, width, 32},
                      t(tool == none ? "fire.to_safe_edge" : "fire.to_scene")))
          act([&] {
            Vec3 goal = tool == none ? w.accessible(f.pos + Vec3{0, 0, -24}) : w.fireApproach(id);
            w.travel(w.player, goal, tool == none ? TaskKind::None : TaskKind::FireResponse,
                     tool == none ? none : id);
            paused = false;
          });
        y += 41;
        if (tool != none && w.near(w.player, f.pos, 7)) {
          if (ui.button("sprayFire" + std::to_string(id), {x, y, width, 32}, t("fire.spray"), true))
            act([&] {
              w.beginExtinguish(w.player, id);
              paused = false;
            });
          y += 41;
        }
      }
      y += 10;
    }
    if (w.activeFires.empty()) {
      y = ui.wrap(x, y, width, t("fire.clear"), 15, hex(0x9fc6af)) + 18;
    }
    if (w.config.mode == Mode::Cheat) {
      if (ui.button("accidentRate", {x, y, width, 32},
                    t("fire.accidents") + " · " + std::to_string(int(w.config.accidentRate)) + "×"))
        w.config.accidentRate = w.config.accidentRate == 0 ? 1 : w.config.accidentRate == 1 ? 3 : 0;
      y += 42;
      if (ui.button("fertilityRate", {x, y, width, 32},
                    t("family.fertility") + " · " + std::to_string(int(w.config.fertility)) + "×"))
        w.config.fertility = w.config.fertility == 0   ? 1
                             : w.config.fertility == 1 ? 3
                             : w.config.fertility == 3 ? 10
                                                       : 0;
      y += 42;
      for (const auto &f : w.facilities)
        if (f.floor == currentFloor && f.open && !f.demolished && !w.activeFires.contains(f.id) &&
            f.kind != FacilityKind::FireStation) {
          if (ui.button("igniteTest", {x, y, width, 32},
                        t("fire.test") + " · " + t(facilityKey(f.kind))))
            act([&] { w.triggerFire(w.player, f.id); });
          y += 42;
          break;
        }
    }
    return y;
  }
  float securityPanel(float x, float y, float width) {
    auto &w = *world;
    auto &r = w.residents[selected];
    bool control = selected == w.player || w.config.mode == Mode::Cheat;
    bool official =
        r.role == Role::Warden || w.config.mode == Mode::Manager || w.config.mode == Mode::Cheat;
    ui.text(x, y, t("security.title"), 23, hex(0xe6e8df));
    y += 37;
    if (ui.button("securityBack", {x, y, width, 31}, t("fire.back"))) {
      securityScreen = false;
      scrollOffset = 0;
    }
    y += 42;
    y = ui.wrap(x, y, width, t("security.description"), 13, hex(0xa9bdbe)) + 16;
    if (w.custodyRecords.contains(selected) && w.custodyRecords.at(selected).active) {
      const auto &custody = w.custodyRecords.at(selected);
      y = ui.wrap(x, y, width,
                  t("security.sentence") + " · " +
                      std::to_string(
                          int(std::ceil(std::max(0., custody.sentenceUntil - w.time) / 3600))) +
                      " " + t("security.hours"),
                  16, hex(0xe5bd8c)) +
          12;
      if (control) {
        if (ui.button(
                "custodyEscape", {x, y, width, 32},
                t(custody.escapeAt < 0 ? "security.attempt_escape" : "security.cancel_escape")))
          act([&] {
            if (custody.escapeAt < 0) {
              w.startEscape(selected);
              paused = false;
            } else
              w.stopEscape(selected);
          });
        y += 43;
        if (custody.escapeAt >= 0)
          y = ui.wrap(x, y, width,
                      t("security.escape_progress") + " " +
                          std::to_string(int(custody.escapeProgress / 60)) + " min",
                      13, hex(0xd2ac89)) +
              12;
      }
    }
    if (control)
      for (std::size_t id = 0; id < w.remains.size(); ++id) {
        const auto &body = w.remains[id];
        if (w.bodyVisible(selected, Id(id))) {
          if (ui.button("examineBody" + std::to_string(id), {x, y, width, 32},
                        t("security.examine_body") + " · #" + std::to_string(body.resident + 1)))
            act([&] {
              if (w.discoverBody(selected, Id(id)) == none)
                notify(t("security.no_violent_case"));
            });
          y += 42;
        }
      }
    if (w.prisonRescues.contains(selected)) {
      y = ui.wrap(x, y, width,
                  t("security.rescue_progress") + " " +
                      std::to_string(int(w.prisonRescues.at(selected).progress)) + " / 300",
                  14, hex(0xe5bd8c)) +
          12;
      if (control && ui.button("cancelRescue", {x, y, width, 32}, t("security.cancel_rescue")))
        act([&] { w.stopPrisonRescue(selected); });
      y += 40;
    }
    std::vector<Id> visible;
    for (auto it = w.incidents.rbegin(); it != w.incidents.rend(); ++it) {
      bool witness = std::any_of(it->witnesses.begin(), it->witnesses.end(),
                                 [&](const Testimony &s) { return s.witness == selected; });
      if ((official && it->reported) ||
          (it->victim == selected &&
           (!it->remoteProperty || it->reported || witness || w.near(selected, it->pos, 4))) ||
          witness || (it->suspect == selected && it->reported))
        visible.push_back(it->id);
    }
    securityPage = std::clamp(securityPage, 0,
                              std::max(0, int(visible.size() - (visible.empty() ? 0 : 1)) / 8));
    if (ui.button("securityPrev", {x, y, width / 2 - 4, 29}, "←")) {
      securityPage = std::max(0, securityPage - 1);
      scrollOffset = 0;
    }
    if (ui.button("securityNext", {x + width / 2 + 4, y, width / 2 - 4, 29}, "→")) {
      securityPage = std::min(std::max(0, (int(visible.size()) - 1) / 8), securityPage + 1);
      scrollOffset = 0;
    }
    y += 42;
    static const char *kinds[] = {"security.queue",      "security.assault", "security.excessive",
                                  "security.murder",     "security.theft",   "security.escape",
                                  "security.obstruction", "security.eviction"};
    for (int n = securityPage * 8; n < std::min(int(visible.size()), securityPage * 8 + 8); ++n) {
      Id id = visible[n];
      const auto &c = w.incidents[id];
      std::string key = std::to_string(id);
      ui.line(x, y, x + width, y, hex(0x3a474b));
      y += 17;
      y = ui.wrap(x, y, width,
                  "#" + std::to_string(id + 1) + " · " + t(kinds[int(c.kind)]) + " · " +
                      t(c.resolved   ? "security.closed"
                        : c.reported ? "security.reported_state"
                                     : "security.unreported"),
                  16, hex(0xd6dfd8)) +
          9;
      y = ui.wrap(x, y, width,
                  t("security.suspect") + " · " +
                      (c.suspect == none ? t("security.unknown")
                                         : w.displayName(c.suspect, locale.language)) +
                      " · " + t("status.floor") + " " +
                      std::to_string(int((c.sceneLocated ? c.scene.y : c.pos.y) / 3) + 1),
                  13, hex(0xa8bdba)) +
          12;
      if (!c.resolved && control) {
        bool witness = std::any_of(c.witnesses.begin(), c.witnesses.end(), [&](const Testimony &s) {
          return s.witness == selected && !s.filed;
        });
        if (witness || (c.victim == selected && !c.reported)) {
          if (ui.button("fileCase" + key, {x, y, width, 31}, t("security.file")))
            act([&] { w.fileCrimeReport(selected, id); });
          y += 40;
        }
        if (r.role == Role::Warden && c.reported) {
          if (ui.button("caseTravel" + key, {x, y, width, 31}, t("security.investigate")))
            act([&] {
              Vec3 goal = w.investigationDestination(selected, id);
              w.travel(selected, goal, TaskKind::Investigate, id);
              w.incidents[id].warden = selected;
              paused = false;
            });
          y += 40;
          if (w.near(selected, c.sceneLocated ? c.scene : c.pos, 4) && !c.inspected) {
            if (ui.button("caseInspect" + key, {x, y, width, 31}, t("security.inspect")))
              act([&] { w.inspectCrimeScene(selected, id); });
            y += 40;
          }
          for (const auto &s : c.witnesses)
            if (!s.filed && w.residents[s.witness].alive &&
                w.near(selected, w.position(s.witness), 2.5f)) {
              if (ui.button("caseInterview" + key + std::to_string(s.witness), {x, y, width, 31},
                            t("security.interview") + " · " +
                                w.displayName(s.witness, locale.language)))
                act([&] { w.interviewWitness(selected, id, s.witness); });
              y += 40;
            }
          if (c.item != none && !w.items[c.item].consumed && w.items[c.item].reservedAt == none) {
            if (ui.button("caseRecover" + key, {x, y, width, 31}, t("security.recover")))
              act([&] { w.recoverEvidence(selected, id, c.item); });
            y += 40;
          }
        }
      }
    }
    if (visible.empty())
      y = ui.wrap(x, y, width, t("security.no_cases"), 14, hex(0xa8bdba)) + 16;
    ui.text(x, y, t("security.property"), 19, hex(0xe6e8df));
    y += 33;
    for (const auto &e : w.evidenceReceipts)
      if (!e.claimed &&
          (w.evidenceAuthority(selected, e.id) || (official && e.carrier == selected))) {
        const auto &i = w.items[e.item];
        y = ui.wrap(x, y, width,
                    "#" + std::to_string(e.id + 1) + " · " + t(itemLabel(i.kind)) + " · " +
                        t(e.locker != none    ? "security.at_locker"
                          : e.carrier != none ? "security.in_transit"
                                              : "security.missing"),
                    14, hex(0xa8bdba)) +
            12;
        if (control && e.locker != none) {
          if (ui.button("evidenceWalk" + std::to_string(e.id), {x, y, width, 31},
                        t("security.to_locker")))
            act([&] {
              w.travel(selected, w.facilities[e.locker].pos + Vec3{1.6f, 0, 1.6f}, TaskKind::None,
                       none);
              paused = false;
            });
          y += 40;
          if (w.evidenceAuthority(selected, e.id) &&
              w.near(selected, w.facilities[e.locker].pos, 3)) {
            if (ui.button("evidenceClaim" + std::to_string(e.id), {x, y, width, 31},
                          t("security.claim")))
              act([&] { w.claimEvidence(selected, e.id); });
            y += 40;
          }
        }
      }
    if (control && r.role == Role::Warden)
      for (const auto &f : w.facilities)
        if (f.kind == FacilityKind::Jail && w.near(selected, f.pos, 4)) {
          if (ui.button("evidenceDeposit", {x, y, width, 31}, t("security.deposit")))
            act([&] { w.depositEvidence(selected, f.id); });
          y += 40;
          break;
        }
    return y;
  }
  enum class InteractionKind {
    None,
    ReleaseLadder,
    ExitVehicle,
    GrabLadder,
    Vehicle,
    Belonging,
    Lift,
    Storage,
    Facility,
    Custody
  };
  struct InteractionTarget {
    InteractionKind kind = InteractionKind::None;
    Id id = none;
  };
  void openSecurityControls() {
    estateScreen = storageScreen = educationOpen = emergencyScreen = informationScreen =
        historyScreen = false;
    securityScreen = true;
    phone = false;
    tab = 0;
    drawerOpen = true;
    scrollOffset = 0;
    mouseLocked = false;
    glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
  }
  void activateInteraction() {
    if (!world)
      return;
    auto &w = *world;
    act([&] {
      const auto target = interactionTarget();
      if (target.kind == InteractionKind::Custody) {
        openSecurityControls();
        return;
      }
      if (target.kind == InteractionKind::ReleaseLadder) {
        w.releaseLadder(selected);
        return;
      }
      if (target.kind == InteractionKind::ExitVehicle) {
        w.exitVehicle(selected);
        return;
      }
      if (target.kind == InteractionKind::GrabLadder) {
        w.grabLadder(selected);
        return;
      }
      if (target.kind == InteractionKind::Vehicle) {
        w.enterVehicle(selected, target.id);
        return;
      }
      if (target.kind == InteractionKind::Belonging) {
        w.collectBelonging(selected, target.id);
        return;
      }
      if (target.kind == InteractionKind::Lift) {
        tab = 1;
        drawerOpen = true;
        scrollOffset = 0;
        mouseLocked = false;
        glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
        return;
      }
      if (target.kind == InteractionKind::Storage) {
        storageScreen = true;
        selectedStorage = target.id;
        selectedStorageFacility = w.storageLeases[target.id].facility;
        tab = 0;
        drawerOpen = true;
        scrollOffset = 0;
        mouseLocked = false;
        glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
        return;
      }
      if (target.kind != InteractionKind::Facility)
        return;
      Id best = target.id;
      auto &f = w.facilities[best];
      if (f.kind == FacilityKind::Reception) {
        if (!w.operational(f.id))
          throw std::runtime_error(w.availability(f.id));
        helpOpen = true;
        mouseLocked = false;
        glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
      } else if (f.kind == FacilityKind::Jail) {
        openSecurityControls();
      } else if (f.kind == FacilityKind::Locker) {
        storageScreen = true;
        selectedStorageFacility = f.id;
        selectedStorage = none;
        tab = 0;
        drawerOpen = true;
        scrollOffset = 0;
        mouseLocked = false;
        glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
      } else if (f.kind == FacilityKind::Elevator) {
        tab = 1;
        drawerOpen = true;
        mouseLocked = false;
        glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
      } else if (f.kind == FacilityKind::Dealership || f.kind == FacilityKind::Parking ||
                 f.kind == FacilityKind::Ramp || f.kind == FacilityKind::FreightLift) {
        networkTab = 4;
        networkScroll = 0;
        phone = true;
        mouseLocked = false;
        glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
      } else if (f.kind == FacilityKind::Terminal || f.kind == FacilityKind::Office) {
        w.useTerminal(selected, best, 30);
        openNetwork();
      } else
        w.joinQueue(selected, best);
    });
  }
  InteractionTarget interactionTarget() {
    auto &w = *world;
    const auto &r = w.residents[selected];
    if (!r.alive || !r.present || r.lift != none || r.ambulance != none || r.carriedBy != none ||
        r.medicalDuty != none)
      return {};
    if (w.inCustody(selected))
      return {InteractionKind::Custody};
    if (r.ladder >= 0)
      return {InteractionKind::ReleaseLadder};
    if (r.vehicle != none)
      return {InteractionKind::ExitVehicle};
    if (w.nearbyLadder(selected) >= 0)
      return {InteractionKind::GrabLadder};
    for (const auto &v : w.vehicles)
      if (v.owner == r.account && w.near(selected, v.pos, 2.5f))
        return {InteractionKind::Vehicle, v.id};
    refreshLooseItems();
    Id closest = none;
    float distance = 1.8f;
    Vec3 pos = w.position(selected);
    for (Id id : looseItemList) {
      const auto &item = w.items[id];
      if (item.owner != r.account || item.carrier != none || item.consumed ||
          item.storedAt != none || item.reservedAt != none || item.seller != none ||
          std::abs(item.pos.y - pos.y) > .5f)
        continue;
      if (item.order != none && w.orders[item.order].state != OrderState::Delivered &&
          w.orders[item.order].state != OrderState::Lost)
        continue;
      float d = length(item.pos - pos);
      if (d < distance && (w.lineOfSight(pos + Vec3{0, 1.4f, 0}, item.pos + Vec3{0, .3f, 0}) ||
                           w.lineOfSight(pos + Vec3{0, .35f, 0}, item.pos + Vec3{0, .15f, 0}))) {
        closest = id;
        distance = d;
      }
    }
    if (closest != none)
      return {InteractionKind::Belonging, closest};
    for (const auto &lift : w.lifts)
      if (w.standingInLift(selected, lift.id) ||
          (w.near(selected, w.liftDoor(currentFloor), 3) &&
           std::find(w.facilities[lift.facility].stops.begin(),
                     w.facilities[lift.facility].stops.end(),
                     currentFloor) != w.facilities[lift.facility].stops.end()))
        return {InteractionKind::Lift, lift.id};
    for (const auto &l : w.storageLeases)
      if (!l.released && w.near(selected, w.storagePosition(l.id), 2.2f))
        return {InteractionKind::Storage, l.id};
    closest = none;
    distance = 3;
    for (const auto &f : w.facilities) {
      float d = length(facilityApproach(f) - pos);
      if (f.open && !f.demolished && d < distance &&
          w.lineOfSight(pos + Vec3{0, 1.4f, 0}, facilityApproach(f) + Vec3{0, 1.4f, 0})) {
        closest = f.id;
        distance = d;
      }
    }
    return closest == none ? InteractionTarget{}
                           : InteractionTarget{InteractionKind::Facility, closest};
  }
  std::string interactionPrompt() {
    auto &w = *world;
    const auto target = interactionTarget();
    switch (target.kind) {
    case InteractionKind::Custody:
      return "E · " + t("security.title");
    case InteractionKind::ReleaseLadder:
      return t("ladder.controls");
    case InteractionKind::ExitVehicle:
      return "E · " + t("vehicle.exit");
    case InteractionKind::GrabLadder:
      return t("ladder.grab");
    case InteractionKind::Vehicle:
      return "E · " + t("vehicle.drive");
    case InteractionKind::Belonging:
      return "E · " + t("estate.collect") + " · " + t(itemLabel(w.items[target.id].kind));
    case InteractionKind::Lift:
      return "E · " + t("hint.lift");
    case InteractionKind::Storage:
      return "E · " + t("storage.open");
    case InteractionKind::Facility: {
      const auto &f = w.facilities[target.id];
      std::string name = t(facilityKey(f.kind));
      if (f.kind == FacilityKind::Reception && !w.operational(f.id))
        return name + " · " + t(w.availability(f.id));
      if (f.kind == FacilityKind::Reception || f.kind == FacilityKind::Jail ||
          f.kind == FacilityKind::Locker || f.kind == FacilityKind::Elevator ||
          f.kind == FacilityKind::Dealership || f.kind == FacilityKind::Parking ||
          f.kind == FacilityKind::Ramp || f.kind == FacilityKind::FreightLift)
        return "E · " + t("hint.open") + " · " + name;
      if (!w.operational(f.id))
        return name + " · " + t(w.availability(f.id));
      if (!w.accessAllowed(selected, f.id) ||
          (f.kind == FacilityKind::Office &&
           w.residents[selected].employer != w.operatingAccount(f.id)))
        return name + " · " + t("hint.restricted");
      if (f.kind == FacilityKind::Terminal || f.kind == FacilityKind::Office)
        return "E · " + t("hint.computer") + " · " +
               preciseMoney(f.kind == FacilityKind::Office ? 0 : f.price * 30);
      if (w.residents[selected].queuedAt == f.id)
        return name + " · " +
               t(w.residents[selected].activity == Activity::Using ? "hint.serving"
                                                                   : "hint.in_queue");
      if (f.stock <= 0)
        return "E · " + t("hint.queue") + " · " + name + " · " + t("hint.supplies");
      return "E · " + t("hint.queue") + " · " + name + " · " + std::to_string(f.queue.size()) +
             " " + t("hint.waiting") + " · " + preciseMoney(f.price);
    }
    default:
      return t("hud.controls");
    }
  }
  void refreshLooseItems() {
    if (!world)
      return;
    auto &w = *world;
    if (looseItemFloor == currentFloor && looseItemCount == w.items.size() &&
        glfwGetTime() < nextLooseItems)
      return;
    looseItemList.clear();
    looseItemFloor = currentFloor;
    looseItemCount = w.items.size();
    nextLooseItems = glfwGetTime() + .5;
    for (const auto &item : w.items) {
      if (item.consumed || item.carrier != none || item.storedAt != none ||
          item.reservedAt != none || item.kind == ItemKind::Materials ||
          item.kind == ItemKind::Waste || std::abs(item.pos.y - currentFloor * 3.f) > 6.1f)
        continue;
      int floor = int(std::round(item.pos.y / 3));
      if (floor < 0 || floor >= w.config.floors || std::abs(item.pos.y - floor * 3.f) > .2f ||
          !w.layout(floor).supported(item.pos))
        continue;
      looseItemList.push_back(item.id);
    }
  }
  float estatePanel(float x, float y, float width) {
    auto &w = *world;
    Id actor = selected;
    bool control = actor == w.player || w.config.mode == Mode::Cheat;
    ui.text(x, y, t("estate.title"), 23, hex(0xe6e8df));
    y += 40;
    if (ui.button("estateBack", {x, y, width, 31}, t("fire.back"))) {
      estateScreen = false;
      scrollOffset = 0;
    }
    y += 43;
    y = ui.wrap(x, y, width, t("estate.help"), 13, hex(0x9fb4b7)) + 16;
    if (control && w.residents[actor].alive) {
      if (ui.button("estateWillOpen", {x, y, width, 32}, t("estate.will"), estateWillOpen))
        estateWillOpen = !estateWillOpen;
      y += 42;
    }
    if (control && w.residents[actor].alive && estateWillOpen) {
      ui.text(x, y, t("estate.nominee_id"), 13, hex(0xa5cbb9));
      y += 25;
      ui.input("personalHeir", {x, y, width / 2 - 5, 32}, personalHeir, true);
      if (ui.button("personalHeirSave", {x + width / 2 + 5, y, width / 2 - 5, 32}, t("nav.save")))
        act([&] {
          int number = 0;
          std::size_t used = 0;
          try {
            number = std::stoi(personalHeir, &used);
          } catch (const std::exception &) {
            throw std::runtime_error("estate.error.nominee");
          }
          if (used != personalHeir.size() ||
              (number != -1 && (number < 1 || std::size_t(number) > w.residents.size())))
            throw std::runtime_error("estate.error.nominee");
          w.nominatePersonalHeir(actor, number == -1 ? none : number - 1);
        });
      y += 43;
      if (w.personalHeirs.contains(actor))
        y = ui.wrap(x, y, width,
                    t("estate.nominee") + " · " +
                        w.displayName(w.personalHeirs.at(actor), locale.language),
                    14, hex(0xa5cbb9)) +
            12;
    }
    for (const auto &e : w.estates) {
      if (e.deceased != actor && e.beneficiary != actor && w.config.mode != Mode::Cheat)
        continue;
      y = ui.wrap(x, y, width,
                  w.displayName(e.deceased, locale.language) + " · " +
                      t(e.accepted              ? "estate.accepted_status"
                        : e.beneficiary == none ? "estate.unclaimed"
                                                : "estate.offered"),
                  17, hex(0xe0bc76)) +
          12;
      if (e.beneficiary != none)
        y = ui.wrap(x, y, width,
                    t("estate.nominee") + " · " + w.displayName(e.beneficiary, locale.language), 13,
                    hex(0x9fb4b7)) +
            10;
      if (!e.accepted) {
        y = ui.wrap(x, y, width, t("estate.value") + " " + money(w.estateValuation(e.id)), 14,
                    hex(0xa5cbb9)) +
            9;
        y = ui.wrap(x, y, width, t("estate.debt") + " " + money(w.estateLiabilities(e.id)), 14,
                    hex(0xd7ad84)) +
            12;
        if (w.time < e.reviewAt)
          y = ui.wrap(x, y, width,
                      t("estate.wait") + " " +
                          std::to_string(int(std::ceil((e.reviewAt - w.time) / 3600))) + " h",
                      13, hex(0x9fb4b7)) +
              12;
        if (control && e.beneficiary == actor) {
          if (w.time >= e.reviewAt && ui.button("acceptEstate" + std::to_string(e.id),
                                                {x, y, width, 34}, t("estate.accept")))
            act([&] {
              w.acceptEstate(actor, e.id);
              nextEstateList = 0;
            });
          if (w.time >= e.reviewAt)
            y += 42;
          if (ui.button("declineEstate" + std::to_string(e.id), {x, y, width, 32},
                        t("estate.decline")))
            act([&] { w.declineEstate(actor, e.id); });
          y += 42;
        }
      } else {
        y = ui.wrap(x, y, width, t("estate.distributed") + " " + money(e.distributed), 14,
                    hex(0xa5cbb9)) +
            10;
        y = ui.wrap(x, y, width, t("estate.inherited_debt") + " " + money(e.inheritedDebt), 13,
                    hex(0xd7ad84)) +
            10;
      }
    }
    if (control && (estateListActor != actor || glfwGetTime() >= nextEstateList)) {
      estateItemList.clear();
      estateListActor = actor;
      nextEstateList = glfwGetTime() + .5;
      for (const auto &item : w.items)
        if (item.owner == w.residents[actor].account && !item.consumed && item.carrier == none &&
            item.storedAt == none && item.reservedAt == none)
          estateItemList.push_back(item.id);
    }
    if (control)
      for (Id id : estateItemList) {
        const auto &item = w.items[id];
        if (item.owner != w.residents[actor].account || item.consumed || item.carrier != none ||
            item.storedAt != none || item.reservedAt != none || item.seller != none ||
            item.kind == ItemKind::Materials || item.kind == ItemKind::Waste)
          continue;
        y = ui.wrap(x, y, width,
                    t(itemLabel(item.kind)) + " #" + std::to_string(item.id + 1) + " · " +
                        t("status.floor") + " " +
                        std::to_string(int(std::round(item.pos.y / 3)) + 1),
                    14, hex(0xb3c3be)) +
            9;
        if (ui.button("estateWalk" + std::to_string(item.id), {x, y, width / 2 - 4, 31},
                      t("action.walk")))
          act([&] {
            w.travel(actor, w.belongingApproach(actor, item.id), TaskKind::None, none);
            paused = false;
          });
        if (ui.button("estateCollect" + std::to_string(item.id),
                      {x + width / 2 + 4, y, width / 2 - 4, 31}, t("estate.collect")))
          act([&] { w.collectBelonging(actor, item.id); });
        y += 40;
      }
    return y + 12;
  }
  float storagePanel(float x, float y, float width) {
    auto &w = *world;
    auto &r = w.residents[selected];
    bool control = selected == w.player || w.config.mode == Mode::Cheat;
    ui.text(x, y, t("storage.title"), 23, hex(0xe6e8df));
    y += 40;
    if (ui.button("storageBack", {x, y, width, 31}, t("fire.back"))) {
      storageScreen = false;
      scrollOffset = 0;
    }
    y += 43;
    y = ui.wrap(x, y, width,
                t(selectedStorage == none ? "storage.description" : "storage.short_help"), 12,
                hex(0x9fb4b7)) +
        16;
    if (selectedStorageFacility == none ||
        std::size_t(selectedStorageFacility) >= w.facilities.size())
      selectedStorageFacility = w.nearest(selected, FacilityKind::Locker);
    if (selectedStorageFacility != none && selectedStorage == none) {
      const auto &f = w.facilities[selectedStorageFacility];
      y = ui.wrap(x, y, width,
                  t(facilityKey(f.kind)) + " · " + t("status.floor") + " " +
                      std::to_string(f.floor + 1) + " · " + money(f.price) + t("storage.per_day"),
                  14, hex(0xa5cbb9)) +
          12;
      if (control) {
        for (bool pantry : {false, true}) {
          if (pantry && w.householdOf(selected) == none)
            continue;
          if (ui.button(pantry ? "rentPantry" : "rentPrivateStorage", {x, y, width, 32},
                        t(pantry ? "storage.rent_shared" : "storage.rent_private")))
            act([&] {
              Id group = pantry ? w.householdOf(selected) : none;
              if (w.near(selected, f.pos, 3) || w.atServiceEntrance(selected, f.id))
                selectedStorage = w.rentStorage(selected, f.id, group);
              else {
                w.residentPlans[selected].storageGroup = group;
                w.travel(selected, w.serviceApproach(f.id), TaskKind::StorageRent, f.id);
                paused = false;
              }
            });
          y += 40;
        }
      }
    }
    std::vector<Id> leases;
    for (const auto &l : w.storageLeases)
      if ((!l.released || l.arrears > 0) &&
          (l.holder == r.account || w.storagePermission(selected, l.id) ||
           (!l.released && w.near(selected, w.storagePosition(l.id), 3))))
        leases.push_back(l.id);
    for (Id id : leases) {
      auto &l = w.storageLeases[id];
      if (ui.button("selectStorage" + std::to_string(id), {x, y, width, 32},
                    t("storage.locker") + " #" + std::to_string(l.slot + 1) + " · " +
                        std::to_string(l.items.size()) + " / 12",
                    id == selectedStorage))
        selectedStorage = id;
      y += 40;
      if (id != selectedStorage)
        continue;
      y = ui.wrap(x, y, width,
                  w.displayName(l.custodian, locale.language) + " · " + money(l.dailyRent) +
                      t("storage.per_day"),
                  13, hex(0xb3c3be)) +
          10;
      if (l.arrears > 0)
        y = ui.wrap(x, y, width, t("storage.arrears") + " " + money(l.arrears), 13, hex(0xe1b280)) +
            12;
      if (!l.released && std::any_of(w.projects.begin(), w.projects.end(), [&](const Project &p) {
            return p.facility == l.facility && p.demolition &&
                   p.state == ProjectState::AwaitingConsent;
          }))
        y = ui.wrap(x, y, width, t("storage.displacement_notice"), 13, hex(0xe1b280)) + 10;
      if (!control)
        continue;
      if (!l.released) {
        if (!w.near(selected, w.storagePosition(id), 2.2f) &&
            ui.button("walkStorage" + std::to_string(id), {x, y, width, 31}, t("storage.walk")))
          act([&] {
            w.travel(selected, w.storagePosition(id), TaskKind::None, none);
            paused = false;
          });
        if (!w.near(selected, w.storagePosition(id), 2.2f))
          y += 39;
        if (w.near(selected, w.storagePosition(id), 2.2f) && w.storagePermission(selected, id)) {
          if (ui.button("openStorage" + std::to_string(id), {x, y, width, 31},
                        t(l.open ? "storage.close" : "storage.open")))
            act([&] { w.setStorageOpen(selected, id, !l.open); });
          y += 39;
        }
      }
      if (l.holder == r.account) {
        if (l.arrears > 0) {
          if (ui.button("payStorage" + std::to_string(id), {x, y, width, 31}, t("storage.pay")))
            act([&] { w.payStorageArrears(selected, id); });
          y += 39;
        }
        if (!l.released && l.items.empty()) {
          if (ui.button("releaseStorage" + std::to_string(id), {x, y, width, 31},
                        t("storage.release")))
            act([&] { w.releaseStorage(selected, id); });
          y += 39;
        }
      }
      if (l.open && w.near(selected, w.storagePosition(id), 2.2f)) {
        auto contents = l.items;
        for (Id item : contents) {
          y = ui.wrap(x, y, width,
                      t(itemLabel(w.items[item].kind)) + " #" + std::to_string(item + 1) + " · " +
                          t(w.items[item].sharedWith == none ? "storage.private"
                                                             : "storage.shared_label"),
                      13, hex(0xc1cbb7)) +
              7;
          bool allowed = w.storageItemAllowed(selected, item);
          if (ui.button("takeStored" + std::to_string(item), {x, y, width, 29},
                        t(allowed ? "storage.take" : "storage.steal")))
            act([&] { w.withdrawStorage(selected, item, !allowed); });
          y += 37;
        }
        if (w.storagePermission(selected, id) && l.active && !l.released) {
          auto carried = r.items;
          for (Id item : carried) {
            const auto &i = w.items[item];
            if (i.carrier != selected || i.owner != r.account || i.consumed ||
                i.reservedAt != none || i.id == r.outfit || i.kind == ItemKind::Materials ||
                i.kind == ItemKind::Waste || i.seller != none || w.itemInUse(item))
              continue;
            y = ui.wrap(x, y, width, t(itemLabel(i.kind)) + " #" + std::to_string(item + 1), 13,
                        hex(0xa3bbb4)) +
                7;
            if (ui.button("deposit" + std::to_string(item), {x, y, width / 2 - 3, 29},
                          t("storage.store")))
              act([&] { w.depositStorage(selected, id, item); });
            if (l.household != none &&
                (i.kind == ItemKind::Food || i.kind == ItemKind::Medicine ||
                 i.kind == ItemKind::Clothes) &&
                ui.button("shareStored" + std::to_string(item),
                          {x + width / 2 + 3, y, width / 2 - 3, 29}, t("storage.share")))
              act([&] { w.depositStorage(selected, id, item, true); });
            y += 37;
          }
        }
      }
    }
    return y;
  }
  float educationPanel(float x, float y, float width) {
    auto &w = *world;
    auto &r = w.residents[selected];
    ui.text(x, y, t("education.title"), 23, hex(0xe6e8df));
    y += 40;
    if (ui.button("learningBack", {x, y, width, 31}, t("fire.back"))) {
      educationOpen = false;
      scrollOffset = 0;
    }
    y += 43;

    auto record = w.education.find(selected);
    bool activeClass = record != w.education.end() && record->second.school != none &&
                       r.queuedAt == record->second.school;
    y = ui.wrap(x, y, width, t(activeClass ? "education.active_help" : "education.explain"), 12,
                hex(0x9fb4b7)) +
        16;
    for (int subject = 0; subject < 3; ++subject) {
      if (activeClass && subject != record->second.subject)
        continue;
      int skill = record == w.education.end() ? 0 : int(record->second.skills[subject] * 100);
      y = ui.wrap(x, y, width,
                  t("education.subject" + std::to_string(subject)) + " · " + std::to_string(skill) +
                      " / 100",
                  14, hex(0xb8c8c9)) +
          8;
      Id school = w.serviceChoice(selected, FacilityKind::School);
      if (!activeClass && school != none &&
          ui.button("enroll" + std::to_string(subject), {x, y, width, 30},
                    t("education.enroll") + " · " + money(w.facilities[school].price)))
        act([&] {
          w.enrollLesson(selected, school, subject);
          paused = false;
        });
      if (!activeClass)
        y += 38;
    }
    if (record != w.education.end() && record->second.school != none &&
        r.queuedAt == record->second.school && r.activity == Activity::Using) {
      const auto &lesson = record->second;
      int k = lesson.seed + 1;
      for (int q = 0; q < 3; ++q) {
        y = ui.wrap(x, y, width,
                    t("education.q" + std::to_string(lesson.subject) + std::to_string(q)), 13,
                    hex(0xc1cbb7)) +
            8;
        std::string data;
        if (lesson.subject == 0)
          data = q == 2
                     ? std::to_string(k) + ", " + std::to_string(k + 1) + ", " + std::to_string(k)
                     : "-2, 0, " + std::to_string(k) + ", " + std::to_string(k + 1);
        else if (lesson.subject == 1)
          data = q == 0 ? std::to_string(k) + ", " + std::to_string(k + 2) + ", " +
                              std::to_string(k + 1)
                        : std::to_string(q == 1 ? k + 1 : k) + ", " +
                              std::to_string(q == 1 ? k + 3 : k + 2);
        else
          data = q == 0   ? std::to_string(k) + ", " + std::to_string(k + 3)
                 : q == 1 ? std::to_string(k + 3)
                          : std::to_string(k) + ", " + std::to_string(2 * k + 3);
        y = ui.wrap(x, y, width, data, 14, hex(0xb8c8c9)) + 8;
        auto choices = w.lessonChoices(selected, q);
        for (int option = 0; option < 4; ++option) {
          if (ui.button("lesson" + std::to_string(q) + "_" + std::to_string(option),
                        {x + option * (width / 4), y, width / 4 - 4, 30},
                        std::to_string(choices[option]), lesson.answers[q] == option))
            act([&] { w.answerLesson(selected, q, option); });
        }
        y += 40;
      }
    }
    return y;
  }
  std::string informationKindLabel(InformationKind kind) {
    switch (kind) {
    case InformationKind::Service:
      return t("info.service");
    case InformationKind::Work:
      return t("info.work");
    case InformationKind::Trade:
      return t("info.trade");
    case InformationKind::Help:
      return t("info.help");
    case InformationKind::Threat:
      return t("info.threat");
    case InformationKind::Witness:
      return t("info.witness");
    }
    return t("info.service");
  }
  std::string informationDescription(const Information &info) {
    std::string text = informationKindLabel(info.kind) + " · ";
    if (info.kind == InformationKind::Service || info.kind == InformationKind::Work) {
      text += t(facilityKey(FacilityKind(info.detail))) + " · #" + std::to_string(info.subject + 1);
      text += " · " + t(info.kind == InformationKind::Work ? "info.wage" : "info.price") + " " +
              preciseMoney(info.price);
      if (info.kind == InformationKind::Service)
        text += " · " + t("info.stock") + " " + std::to_string(info.stock) + " · " +
                t("info.queue") + " " + std::to_string(info.waiting);
      text += " · " + t(info.available ? "info.available" : "info.unavailable");
    } else if (info.kind == InformationKind::Trade) {
      text += t(itemLabel(ItemKind(info.detail))) + " #" + std::to_string(info.subject + 1) +
              " · " + preciseMoney(info.price);
    } else if (info.kind == InformationKind::Help) {
      text += world->displayName(info.subject, locale.language) + " · " +
              t(info.detail == 2   ? "info.need_care"
                : info.detail == 1 ? "info.need_water"
                                   : "info.need_food");
    } else {
      static const char *crimes[] = {
          "security.queue", "security.assault", "security.excessive",  "security.murder",
          "security.theft", "security.escape",  "security.obstruction", "security.eviction"};
      text += t(crimes[info.detail]) + " · #" + std::to_string(info.subject + 1) + " · " +
              (info.suspect == none ? t("info.unidentified")
                                    : world->displayName(info.suspect, locale.language));
    }
    return text;
  }
  std::string informationProvenance(const Information &info, bool received = true) {
    return t("info.origin") + " " + world->displayName(info.origin, locale.language) + " · " +
           t("info.via") + " " + world->displayName(info.via, locale.language) + " · " +
           t("info.observed") + " " + timeLabel(info.observedAt) +
           (received ? " · " + t("info.learned") + " " + timeLabel(info.learnedAt) : "");
  }
  Id informationRecipient() {
    try {
      std::size_t count = 0;
      int value = std::stoi(recipient, &count);
      if (count == recipient.size() && value > 0 && std::size_t(value) <= world->residents.size())
        return value - 1;
    } catch (const std::exception &) {
    }
    throw std::runtime_error("info.error.contact");
  }
  float informationPanel(float x, float y, float width) {
    auto &w = *world;
    ui.text(x, y, t("info.title"), 23, hex(0xe6e8df));
    y += 38;
    if (ui.button("informationBack", {x, y, width, 31}, t("fire.back"))) {
      informationScreen = false;
      scrollOffset = 0;
    }
    y += 41;
    y = ui.wrap(x, y, width, t("info.explain"), 13, hex(0xa9bdbe)) + 14;
    if (ui.button("informationObserve", {x, y, width, 32}, t("info.observe")))
      act([&] { w.collectInformation(selected); });
    y += 42;
    ui.text(x, y, t("network.recipient"), 13, hex(0xa9bdbe));
    y += 23;
    ui.input("informationRecipient", {x, y, width, 32}, recipient, true);
    y += 44;
    auto found = w.residentInformation.find(selected);
    if (found == w.residentInformation.end() || found->second.empty())
      return ui.wrap(x, y, width, t("info.empty"), 14, hex(0xa9bdbe)) + 20;
    auto notes = found->second;
    for (auto it = notes.rbegin(); it != notes.rend(); ++it) {
      const auto &info = *it;
      std::string key = std::to_string(info.id);
      y = ui.wrap(x, y, width, informationDescription(info), 14, hex(0xc0d4c5)) + 9;
      y = ui.wrap(x, y, width, informationProvenance(info), 12, hex(0x9bb0b3)) + 8;
      std::string status = t(info.channel == InformationChannel::Observation    ? "info.direct"
                             : info.channel == InformationChannel::Conversation ? "info.spoken"
                                                                                : "info.device");
      status += " · " + t(w.informationStale(info) ? "info.stale" : "info.fresh");
      status += info.locationKnown ? " · " + t("info.floor") + " " +
                                         std::to_string(int(std::floor(info.where.y / 3)) + 1)
                                   : " · " + t("info.no_location");
      y = ui.wrap(x, y, width, status, 12, hex(w.informationStale(info) ? 0xd5ad7c : 0x9bb0b3)) +
          12;
      if (info.locationKnown) {
        if (ui.button("informationFollow" + key, {x, y, width, 30}, t("info.follow")))
          act([&] {
            w.followInformation(selected, info.id);
            paused = false;
          });
        y += 38;
      }
      if (ui.button("informationSpeak" + key, {x, y, width / 2 - 4, 30}, t("info.tell")))
        act([&] { w.shareInformation(selected, informationRecipient(), info.id); });
      if (ui.button("informationSend" + key, {x + width / 2 + 4, y, width / 2 - 4, 30},
                    t("info.send")))
        act([&] { w.shareInformation(selected, informationRecipient(), info.id, true); });
      y += 38;
      if (info.kind == InformationKind::Threat || info.kind == InformationKind::Witness) {
        if (ui.button("informationReport" + key, {x, y, width, 30}, t("info.report")))
          act([&] { w.reportInformation(selected, info.id); });
        y += 38;
      }
      ui.line(x, y, x + width, y, hex(0x34464b));
      y += 18;
    }
    return y;
  }
  void openHistory(Id contact = none) {
    auto &w = *world;
    if (historyViewer != selected) {
      historySearch.clear();
      historyFilter = historyPage = encounterPage = decisionPage = 0;
    }
    historyViewer = selected;
    historyContacts = w.knownContacts(selected);
    nextHistoryRefresh = glfwGetTime() + 1;
    historyContact =
        std::find(historyContacts.begin(), historyContacts.end(), contact) != historyContacts.end()
            ? contact
            : none;
    historyScreen = true;
    informationScreen = false;
    historyTab = 0;
    estateScreen = storageScreen = educationOpen = securityScreen = emergencyScreen = false;
    scrollOffset = 0;
  }
  void contactMessages(Id contact) {
    if (!world->hasDevice(selected)) {
      notify(t("network.offline"));
      return;
    }
    messageViewer = selected;
    messageContact = contact;
    messagePage = 0;
    messageCacheActor = none;
    networkScroll = 0;
    recipient = std::to_string(contact + 1);
    networkTab = 1;
    openNetwork();
  }
  float historyPages(const std::string &key, int &page, std::size_t count, int size, float x,
                     float y, float width) {
    int maximum = std::max(0, (int(count) - 1) / size);
    page = std::clamp(page, 0, maximum);
    if (ui.button(key + "Prev", {x, y, 62, 29}, "←") && page > 0) {
      --page;
      scrollOffset = 0;
    }
    ui.text(x + 74, y + 7,
            t("history.page") + " " + std::to_string(page + 1) + " / " +
                std::to_string(maximum + 1),
            12, hex(0x9bb0b3));
    if (ui.button(key + "Next", {x + width - 62, y, 62, 29}, "→") && page < maximum) {
      ++page;
      scrollOffset = 0;
    }
    return y + 40;
  }
  static std::string historySearchKey(const std::string &text) {
    std::string result;
    for (std::size_t i = 0; i < text.size(); ++i) {
      unsigned char c = text[i];
      if (c == 0xc3 && i + 1 < text.size()) {
        unsigned char next = text[i + 1];
        unsigned cp = next >= 0x80 && next <= 0xbf ? 0xc0 + next - 0x80 : 0;
        if (cp >= 0xc0 && cp <= 0xde && cp != 0xd7)
          cp += 32;
        const char *plain = nullptr;
        if (cp >= 0xe0 && cp <= 0xe5)
          plain = "a";
        else if (cp == 0xe6)
          plain = "ae";
        else if (cp == 0xe7)
          plain = "c";
        else if (cp >= 0xe8 && cp <= 0xeb)
          plain = "e";
        else if (cp >= 0xec && cp <= 0xef)
          plain = "i";
        else if (cp >= 0xf2 && cp <= 0xf6)
          plain = "o";
        else if (cp >= 0xf9 && cp <= 0xfc)
          plain = "u";
        else if (cp == 0xfd || cp == 0xff)
          plain = "y";
        if (plain) {
          result += plain;
          ++i;
          continue;
        }
      }
      if (c == 0xc5 && i + 1 < text.size()) {
        unsigned char next = text[i + 1];
        if (next == 0x92 || next == 0x93) {
          result += "oe";
          ++i;
          continue;
        }
        if (next == 0xb8) {
          result += "y";
          ++i;
          continue;
        }
      }
      result += c >= 'A' && c <= 'Z' ? char(c + 'a' - 'A') : char(c);
    }
    auto first = result.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
      return {};
    return result.substr(first, result.find_last_not_of(" \t\r\n") - first + 1);
  }
  float socialHistoryPanel(float x, float y, float width) {
    auto &w = *world;
    if (historyViewer != selected)
      openHistory();
    if (glfwGetTime() >= nextHistoryRefresh) {
      historyContacts = w.knownContacts(selected);
      nextHistoryRefresh = glfwGetTime() + 1;
    }
    ui.text(x, y, t("history.title"), 23, hex(0xe6e8df));
    y += 36;
    y = ui.wrap(x, y, width,
                "#" + std::to_string(selected + 1) + " · " +
                    w.displayName(selected, locale.language),
                13, hex(0xa9bdbe)) +
        12;
    if (ui.button(
            "historyBack", {x, y, width, 30},
            t(historyTab == 0 && historyContact != none ? "history.back_contacts" : "fire.back"))) {
      if (historyTab == 0 && historyContact != none)
        historyContact = none;
      else
        historyScreen = false;
      scrollOffset = 0;
    }
    y += 40;
    const char *tabs[] = {"history.contacts", "history.decisions", "history.reports"};
    for (int i = 0; i < 3; ++i)
      if (ui.button("historyTab" + std::to_string(i),
                    {x + i * (width + 6) / 3, y, (width - 12) / 3, 30}, t(tabs[i]), false,
                    historyTab == i)) {
        if (i == 2)
          informationScreen = true;
        else
          historyTab = i;
        scrollOffset = 0;
      }
    y += 41;
    if (historyTab == 1) {
      y = ui.wrap(x, y, width, t("choice.explain"), 12, hex(0x9bb0b3)) + 14;
      auto found = w.socialChoices.find(selected);
      if (found == w.socialChoices.end() || found->second.empty())
        return ui.wrap(x, y, width, t("choice.empty"), 14, hex(0xa9bdbe)) + 24;
      const auto &notes = found->second;
      y = historyPages("decisionPages", decisionPage, notes.size(), 4, x, y, width);
      static const char *kinds[] = {"choice.help", "choice.share", "choice.theft", "choice.report",
                                    "choice.surrender"};
      for (int n = decisionPage * 4; n < std::min(int(notes.size()), decisionPage * 4 + 4); ++n) {
        const auto &note = notes[notes.size() - 1 - n];
        std::string label = timeLabel(note.time) + " · " + t(kinds[int(note.kind)]) + " · " +
                            t(note.willing ? "choice.yes" : "choice.no");
        if (note.other != none)
          label += " · " + w.displayName(note.other, locale.language);
        y = ui.wrap(x, y, width, label, 13, hex(0xc0d4c5)) + 7;
        y = ui.wrap(x, y, width, t(note.reason), 12, hex(0x9bb0b3)) + 15;
      }
      return y + 15;
    }
    if (historyContact != none) {
      Id other = historyContact;
      if (std::find(historyContacts.begin(), historyContacts.end(), other) ==
          historyContacts.end()) {
        historyContact = none;
        return y;
      }
      y = ui.wrap(x, y, width,
                  "#" + std::to_string(other + 1) + " · " + w.displayName(other, locale.language),
                  18, hex(0xc0d4c5)) +
          10;
      y = ui.wrap(x, y, width,
                  t(relationshipLabel(w.relationshipStatus(selected, other))) + " · " +
                      t("history.opinion") + " " +
                      std::to_string(int(std::round(w.trust(selected, other) * 100))),
                  13, hex(0xa9bdbe)) +
          12;
      if (ui.button("historyMessage", {x, y, width / 2 - 4, 30}, t("history.messages")))
        contactMessages(other);
      if (ui.button("historyShare", {x + width / 2 + 4, y, width / 2 - 4, 30},
                    t("history.share"))) {
        recipient = std::to_string(other + 1);
        informationScreen = true;
        scrollOffset = 0;
      }
      y += 41;
      auto memories = w.relationshipHistory(selected, other);
      if (memories.empty())
        return ui.wrap(x, y, width, t("history.no_encounters"), 13, hex(0x9bb0b3)) + 25;
      y = historyPages("encounterPages", encounterPage, memories.size(), 4, x, y, width);
      for (int n = encounterPage * 4; n < std::min(int(memories.size()), encounterPage * 4 + 4);
           ++n) {
        const auto &memory = memories[memories.size() - 1 - n];
        float change = selected < other ? memory.changeA : memory.changeB;
        y = ui.wrap(x, y, width, timeLabel(memory.time) + " · " + t(encounterLabel(memory.kind)),
                    14, hex(0xc0d4c5)) +
            7;
        y = ui.wrap(x, y, width,
                    w.displayName(memory.actor, locale.language) + " · " + t("history.change") +
                        " " + (change >= 0 ? "+" : "") +
                        std::to_string(int(std::round(change * 100))),
                    12, hex(change < 0 ? 0xd3a39a : 0x9abcb1)) +
            16;
      }
      return y + 15;
    }
    y = ui.wrap(x, y, width, t("history.private"), 12, hex(0x9bb0b3)) + 13;
    if (ui.input("historySearch", {x, y, width, 31}, historySearch))
      historyPage = 0;
    y += 41;
    const char *filters[] = {"history.all", "social.friend", "social.rival"};
    for (int i = 0; i < 3; ++i)
      if (ui.button("historyFilter" + std::to_string(i),
                    {x + i * (width + 6) / 3, y, (width - 12) / 3, 29}, t(filters[i]), false,
                    historyFilter == i)) {
        historyFilter = i;
        historyPage = 0;
      }
    y += 39;
    std::vector<Id> rows;
    auto search = historySearchKey(historySearch);
    if (!search.empty() && search.front() == '#')
      search.erase(search.begin());
    for (Id other : historyContacts) {
      auto status = w.relationshipStatus(selected, other);
      if ((historyFilter == 1 && status != RelationshipStatus::Friend) ||
          (historyFilter == 2 && status != RelationshipStatus::Rival))
        continue;
      if (!search.empty() &&
          historySearchKey(w.displayName(other, locale.language)).find(search) ==
              std::string::npos &&
          std::to_string(other + 1).find(search) == std::string::npos)
        continue;
      rows.push_back(other);
    }
    y = historyPages("contactPages", historyPage, rows.size(), 4, x, y, width);
    if (rows.empty())
      return ui.wrap(x, y, width, t("history.empty"), 14, hex(0xa9bdbe)) + 24;
    for (int n = historyPage * 4; n < std::min(int(rows.size()), historyPage * 4 + 4); ++n) {
      Id other = rows[n];
      if (ui.button("historyContact" + std::to_string(other), {x, y, width, 32},
                    "#" + std::to_string(other + 1) + " · " +
                        w.displayName(other, locale.language) + " · " +
                        t(relationshipLabel(w.relationshipStatus(selected, other))))) {
        historyContact = other;
        encounterPage = 0;
        scrollOffset = 0;
      }
      y += 40;
    }
    return y + 20;
  }
  float lifePanel(float x, float y, float width) {
    const float lifeStart = y;
    if (estateScreen)
      return estatePanel(x, y, width);
    if (storageScreen)
      return storagePanel(x, y, width);
    if (educationOpen)
      return educationPanel(x, y, width);
    if (securityScreen)
      return securityPanel(x, y, width);
    if (emergencyScreen)
      return emergencyPanel(x, y, width);
    if (informationScreen)
      return informationPanel(x, y, width);
    if (historyScreen)
      return socialHistoryPanel(x, y, width);
    if (ui.button("openEmergencies", {x, y, width, 33}, t("fire.title"))) {
      emergencyScreen = true;
      securityScreen = false;
      scrollOffset = 0;
    }
    y += 45;
    if (ui.button("openSecurity", {x, y, width, 33}, t("security.title"))) {
      securityScreen = true;
      scrollOffset = 0;
    }
    y += 45;
    auto &w = *world;
    auto &r = w.residents[selected];
    ui.text(x, y, w.displayName(selected, locale.language), 26, hex(0xe6e8df));
    ui.text(x, y + 39, "#" + std::to_string(selected + 1) + " · " + t(roleKey(r.role)), 13,
            hex(0xa5cbb9));
    ui.text(x, y + 65,
            t(w.looseBodies.contains(r.id) ? "physics.falling" : activityKey(r.activity)), 15,
            hex(0x99adaf));
    ui.text(x, y + 88,
            t("routine.sleep") + " " + hoursLabel(r.routine.sleepStart, r.routine.sleepHours), 12,
            hex(0x9cafa9));
    if (r.jobSite != none)
      ui.text(x, y + 110,
              t("routine.shift") + " " + hoursLabel(r.routine.shiftStart, r.routine.shiftHours), 12,
              hex(0xa5cbb9));
    y += 145;
    ui.text(x, y, t("status.cash") + "  " + money(w.accounts[r.account].balance), 17,
            hex(0xa5cbb9));
    y += 34;
    meter(x, y, width, t("life.health"), r.health / 100, hex(0x8eb9a3));
    meter(x, y + 54, width, t("life.hunger"), r.hunger, hex(0xdbab72));
    meter(x, y + 108, width, t("life.thirst"), r.thirst, hex(0x79abb9));
    meter(x, y + 162, width, t("life.energy"), r.energy, hex(0xa8b37c));
    meter(x, y + 216, width, t("life.hygiene"), r.hygiene, hex(0x79abb9));
    y += 270;
    ui.text(x, y,
            t("hud.fitness") + " " + std::to_string(int(r.fitness)) + " · " + t("hud.strength") +
                " " + std::to_string(int(r.strength)),
            14, hex(0xb4cbbf));
    y += 32;
    if (ui.button("camera", {x, y, width, 38},
                  t(firstPerson ? "action.observe" : "action.possess")))
      setFirstPerson(!firstPerson);
    y += 48;
    if (ui.button("openNet", {x, y, width, 38}, t("nav.network"), true))
      openNetwork();
    y += 48;
    if (ui.button("styleOpen", {x, y, width, 36}, t("custom.title"))) {
      phone = true;
      networkTab = 5;
      networkScroll = 0;
    }
    y += 44;
    if (ui.button("sleepHome", {x, y, width, 36}, t("life.sleep")))
      act([&] {
        w.sleepAtHome(selected);
        paused = false;
      });
    y += 44;
    if (ui.button("medicalOpen", {x, y, width, 36}, t("network.medical"))) {
      openNetwork();
      networkTab = 6;
      networkScroll = 0;
    }
    y += 44;
    if (ui.button("householdPlan", {x, y, width, 36}, t("autonomy.title")))
      householdOpen = !householdOpen;
    y += 44;
    if (householdOpen) {
      const auto lifeEntry = w.lives.find(selected);
      const LifeState life = lifeEntry == w.lives.end() ? LifeState{} : lifeEntry->second;
      const bool familyControl = selected == w.player || w.config.mode == Mode::Cheat;
      auto familyName = [&](Id who) {
        if (who == none)
          return t("family.unknown");
        std::string name = w.displayName(who, locale.language);
        if (!w.residents[who].alive)
          name += " · " + t("family.deceased");
        else if (!w.residents[who].present)
          name += " · " + t("family.absent");
        return name;
      };
      y = ui.wrap(x, y, width, t("family.title"), 15, hex(0xc1cbb7)) + 10;
      y = ui.wrap(x, y, width,
                  t("family.age") + " · " + std::to_string(r.age) + " · " +
                      t(r.age < 6    ? "family.young"
                        : r.age < 13 ? "family.school_age"
                        : r.age < 18 ? "family.teen"
                        : r.age < 70 ? "family.adult"
                                     : "family.elder"),
                  13, hex(0xa5bfc4)) +
          8;
      for (const auto &[key, who] :
           std::array<std::pair<const char *, Id>, 3>{{{"family.partner", life.partner},
                                                       {"family.mother", life.mother},
                                                       {"family.father", life.father}}})
        y = ui.wrap(x, y, width, t(key) + " · " + familyName(who), 13, hex(0xa5bfc4)) + 8;
      if (r.age < 18) {
        Id guardian = w.guardianOf(selected);
        y = ui.wrap(x, y, width,
                    t("family.guardian") + " · " +
                        (guardian != none ? familyName(guardian)
                         : life.guardian != none ? familyName(life.guardian)
                                                 : t("family.no_guardian")),
                    13, hex(0xc1cbb7)) + 8;
        auto status = w.dependentCareStatus(selected);
        if (status != "family.no_guardian")
          y = ui.wrap(x, y, width, t(status), 12, hex(0x8da5aa)) + 8;
      }
      if (life.pregnantUntil >= 0)
        y = ui.wrap(x, y, width,
                    t("family.due") + " · " + timeLabel(life.pregnantUntil) + " · " +
                        t("family.father") + " · " + familyName(life.pregnancyFather),
                    13, hex(0xc1cbb7)) +
            10;
      if (life.pregnantUntil >= 0 && life.nextBirthAttempt > w.time)
        y = ui.wrap(x, y, width,
                    t("family.capacity") + " · " + timeLabel(life.nextBirthAttempt),
                    12, hex(0xd3b68b)) + 10;
      if (familyControl && r.alive && r.present && r.age >= 18) {
        if (ui.button("familyPlanning", {x, y, width, 34},
                      t(life.wantsChildren ? "family.planning_on" : "family.planning_off")))
          act([&] { w.setFamilyPlanning(selected, !life.wantsChildren); });
        y += 42;
        y = ui.wrap(x, y, width, t("family.planning_explain"), 12, hex(0x8da5aa)) + 12;
        if (life.proposedBy != none && life.proposalUntil >= w.time) {
          y = ui.wrap(x, y, width,
                      t("family.proposal_from") + " · " + familyName(life.proposedBy) + " · " +
                          timeLabel(life.proposalUntil),
                      13, hex(0xa5bfc4)) +
              8;
          if (ui.button("familyAccept", {x, y, width, 34}, t("family.accept")))
            act([&] { w.acceptPartnership(selected); });
          y += 42;
        }
        if (life.partner != none) {
          if (ui.button("familySeparate", {x, y, width, 34}, t("family.separate")))
            act([&] { w.endPartnership(selected); });
          y += 42;
        } else {
          int candidates = 0;
          for (Id other : w.knownContacts(selected)) {
            const auto &candidate = w.residents[other];
            if (other == selected || !candidate.alive || !candidate.present || candidate.age < 18 ||
                !w.near(selected, w.position(other), 2.5f) || w.trust(selected, other) < .3f ||
                w.trust(other, selected) < .3f ||
                (w.lives.contains(other) && w.lives.at(other).partner != none))
              continue;
            if (++candidates > 8)
              break;
            if (ui.button("familyPropose" + std::to_string(other), {x, y, width, 34},
                          t("family.propose") + " · " + w.displayName(other, locale.language)))
              act([&] { w.proposePartnership(selected, other); });
            y += 42;
          }
          if (!candidates)
            y = ui.wrap(x, y, width, t("family.no_candidate"), 12, hex(0x8da5aa)) + 10;
        }
      }
      if (r.age >= 18) {
        if (ui.button("familyPeople", {x, y, width, 34}, t("family.children"))) {
          familyPeopleOpen = !familyPeopleOpen;
          familyPeoplePage = 0;
        }
        y += 42;
        if (familyPeopleOpen) {
          std::vector<Id> relatives;
          for (const auto &[id, record] : w.lives)
            if (record.mother == selected || record.father == selected ||
                record.guardianCandidate == selected || w.guardianOf(id) == selected ||
                (familyControl && record.formerGuardian != none &&
                 w.canAssumeGuardianship(selected, id)))
              relatives.push_back(id);
          if (relatives.empty())
            y = ui.wrap(x, y, width, t("family.no_children"), 12, hex(0x8da5aa)) + 10;
          if (relatives.size() > 6)
            y = historyPages("familyPeople", familyPeoplePage, relatives.size(), 6, x, y, width);
          else
            familyPeoplePage = 0;
          std::size_t first = std::size_t(familyPeoplePage) * 6;
          for (std::size_t i = first; i < std::min(first + 6, relatives.size()); ++i) {
            Id child = relatives[i];
            const auto record = w.lives.at(child);
            y = ui.wrap(x, y, width, familyName(child) + " · " + std::to_string(w.residents[child].age),
                        13, hex(0xa5bfc4)) + 8;
            if (!familyControl || !r.alive || !r.present)
              continue;
            if (record.formerGuardian != none && w.canAssumeGuardianship(selected, child)) {
              y = ui.wrap(x, y, width, t(w.dependentCareStatus(child)), 12, hex(0x8da5aa)) + 8;
              if (w.near(selected, w.position(child), 2.5f)) {
                if (ui.button("familySuccessor" + std::to_string(child), {x, y, width, 32},
                              t("family.guardianship_assume")))
                  act([&] { w.assumeGuardianship(selected, child); });
                y += 40;
              }
            } else if (record.guardianCandidate == selected && record.guardianOfferUntil >= w.time) {
              if (ui.button("familyGuardianAccept" + std::to_string(child), {x, y, width, 32},
                            t("family.guardian_accept")))
                act([&] { w.acceptGuardianship(selected, child); });
              y += 40;
             } else if (w.guardianOf(child) == selected) {
              std::string key = std::to_string(child);
              Money funds = w.dependentFunds(selected, child);
              std::string status = t(w.dependentCareStatus(child));
              if (funds >= 0)
                status += " · " + t("family.care_available") + " " + money(funds);
              y = ui.wrap(x, y, width, status, 12, hex(0x8da5aa)) + 8;
              if (!r.automatic) {
                bool funded = record.careSponsor == selected;
                if (ui.button("familyFunding" + key, {x, y, width, 32},
                              t(funded ? "family.care_funding_on" : "family.care_funding_off")))
                  act([&] { w.setDependentFunding(selected, child, !funded); });
                y += 40;
              }
              if (record.careEscort == selected || w.residents[child].age < 6 ||
                  w.residentHomes[child] == none) {
                bool visiting = record.careEscort == selected;
                if (ui.button("familyCareVisit" + key, {x, y, width, 32},
                              t(visiting ? "family.care_cancel" : "family.care_arrange")))
                  act([&] {
                    if (visiting)
                      w.endDependentVisit(child);
                    else
                      w.startDependentVisit(selected, child);
                  });
                y += 40;
              }
              if (record.guardianCandidate != none && record.guardianOfferUntil >= w.time)
                y = ui.wrap(x, y, width,
                            t("family.guardian_pending") + " · " +
                                familyName(record.guardianCandidate),
                            12, hex(0x8da5aa)) + 8;
              if (!w.near(selected, w.position(child), 2.5f))
                continue;
              int shown = 0;
              for (Id other : w.knownContacts(selected)) {
                const auto &adult = w.residents[other];
                if (other == selected || adult.age < 18 || !adult.alive || !adult.present ||
                    !w.near(selected, w.position(other), 2.5f) ||
                    !w.near(other, w.position(child), 2.5f) ||
                    w.trust(selected, other) < .5f || w.trust(other, selected) < .5f)
                  continue;
                if (++shown > 4)
                  break;
                if (ui.button("familyGuardianOffer" + std::to_string(child) + ":" +
                                  std::to_string(other),
                              {x, y, width, 32}, t("family.guardian_offer") + " · " + familyName(other)))
                  act([&] { w.offerGuardianship(selected, child, other); });
                y += 40;
              }
            }
          }
        }
      }
      y = ui.wrap(x, y, width, t("family.explain"), 12, hex(0x8da5aa)) + 18;
      Money reserve = w.householdReserve(selected);
      y = ui.wrap(x, y, width, t("autonomy.reserve") + " " + money(reserve), 14, hex(0xa5cbb9)) +
          10;
      y = ui.wrap(x, y, width,
                  t("autonomy.spendable") + " " +
                      money(std::max<Money>(0, w.accounts[r.account].balance - reserve)),
                  14, hex(0xa5bfc4)) +
          10;
      auto plan = w.residentPlans.find(selected);
      if (plan != w.residentPlans.end()) {
        const auto &p = plan->second;
        const auto &visit = p.economicVisit;
        if (p.lastChange != PlanChange::None) {
          std::string summary = t("replan.last_change") + " · " + t(planChangeKey(p.lastChange));
          if (p.changedFacility != none)
            summary += " · " + t(facilityKey(w.facilities[p.changedFacility].kind)) + " #" +
                       std::to_string(p.changedFacility + 1);
          y = ui.wrap(x, y, width, summary, 13, hex(0xc1cbb7)) + 10;
          if (p.serviceRetryAt > w.time)
            y = ui.wrap(x, y, width,
                        t("replan.retry") + " · " +
                            std::to_string(int(std::ceil((p.serviceRetryAt - w.time) / 60))) + " " +
                            t("daily.minutes"),
                        12, hex(0xa5bfc4)) +
                10;
        }
        if (r.task == TaskKind::EconomicVisit && visit.facility != none) {
          const auto &f = w.facilities[visit.facility];
          std::string details = t(facilityKey(f.kind)) + " #" + std::to_string(f.id + 1) + " · " +
                                t("status.floor") + " " + std::to_string(f.floor + 1);
          if (visit.kind == EconomicVisitKind::Interview)
            details += " · " + t(roleKey(visit.role));
          const char *label = visit.kind == EconomicVisitKind::Interview  ? "autonomy.visit_job"
                              : visit.kind == EconomicVisitKind::Purchase ? "autonomy.visit_buy"
                                                                          : "autonomy.visit_lease";
          const char *terms = visit.kind == EconomicVisitKind::Interview  ? "info.wage"
                              : visit.kind == EconomicVisitKind::Purchase ? "ownership.price"
                                                                          : "company.rent";
          y = ui.wrap(x, y, width,
                      t(label) + " · " + details + " · " + t(terms) + " " +
                          preciseMoney(visit.price),
                      13, hex(0xc1cbb7)) +
              12;
          if (selected == w.player || w.config.mode == Mode::Cheat) {
            if (ui.button("cancelEconomicVisit", {x, y, width, 34}, t("autonomy.skip_visit")))
              w.interruptEconomicErrand(selected);
            y += 42;
          }
        }
        if (p.savingsTarget != none) {
          const auto &f = w.facilities[p.savingsTarget];
          Money saved =
              std::clamp<Money>(w.accounts[r.account].balance - reserve, 0, p.savingsGoal);
          y = ui.wrap(x, y, width,
                      t("autonomy.savings_goal") + " · " + t(facilityKey(f.kind)) + " #" +
                          std::to_string(f.id + 1) + " · " + preciseMoney(saved) + " / " +
                          preciseMoney(p.savingsGoal),
                      13, hex(0xa5cbb9)) +
              12;
        }
      }
      const auto daily = w.dailyPlan(selected);
      y = ui.wrap(x, y, width, t("daily.title"), 15, hex(0xc1cbb7)) + 10;
      y = ui.wrap(x, y, width, t("daily.policy"), 12, hex(0x8da5aa)) + 12;
      for (const auto &step : daily.steps) {
        std::string line = t(dailyKey(step.need)) + " · " + t(step.reason);
        if (step.facility != none)
          line += " · " + t(facilityKey(w.facilities[step.facility].kind)) + " #" +
                  std::to_string(step.facility + 1);
        if (step.state == DailyState::Planned || step.state == DailyState::Ready) {
          line += " · " + t("daily.in") + " " +
                  std::to_string(int(std::max(0., step.depart - w.time) / 60)) + " " +
                  t("daily.minutes");
          if (step.price > 0)
            line += " · " + preciseMoney(step.price);
        }
        y = ui.wrap(x, y, width, line, 12, hex(0xa5bfc4)) + 10;
      }
      if (plan != w.residentPlans.end()) {
        y = ui.wrap(x, y, width, t(autonomyKey(plan->second.action)), 13, hex(0xc1cbb7)) + 12;
        y = ui.wrap(
                x, y, width,
                t("autonomy.spent") + " " +
                    money(plan->second.day == int(w.time / 86400) ? plan->second.spentToday : 0),
                12, hex(0x8da5aa)) +
            12;
        if (plan->second.order != none) {
          const auto &order = w.orders[plan->second.order];
          y = ui.wrap(x, y, width,
                      t(itemLabel(order.product)) + " · " +
                          t(order.state == OrderState::Delivered   ? "order.delivered"
                            : order.state == OrderState::Cancelled ? "autonomy.cancelled"
                            : order.state == OrderState::Lost      ? "autonomy.parcel_lost"
                                                                   : "autonomy.waiting"),
                      13, hex(0xb9c6c4)) +
              12;
        }
      }
      if (selected == w.player || w.config.mode == Mode::Cheat) {
        if (ui.button("householdAutomatic", {x, y, width, 34},
                      t(r.automatic ? "autonomy.disable" : "autonomy.enable")))
          act([&] {
            r.automatic = !r.automatic;
            if (r.automatic)
              w.schedule(w.time + 1, EventKind::Decide, selected);
            else if (r.task == TaskKind::EconomicVisit || r.task == TaskKind::TradeMeet ||
                     r.task == TaskKind::ShoppingTerminal)
              w.interruptEconomicErrand(selected);
          });
        y += 42;
      }
      Id group = w.householdOf(selected);
      y = ui.wrap(x, y, width, t("household.title"), 15, hex(0xc1cbb7)) + 10;
      if (group == none) {
        if (ui.button("createHousehold", {x, y, width, 32}, t("household.create")))
          act([&] { w.createHousehold(selected); });
        y += 40;
        for (const auto &h : w.households)
          if (h.invitations.contains(selected) && h.invitations.at(selected) >= w.time) {
            if (ui.button("acceptHousehold" + std::to_string(h.id), {x, y, width, 32},
                          t("household.join") + " · " + w.displayName(h.founder, locale.language)))
              act([&] { w.acceptHousehold(selected, h.id); });
            y += 40;
          }
      } else {
        for (Id member : w.households[group].members)
          y = ui.wrap(x, y, width,
                      w.displayName(member, locale.language) + " · " + t("talk.trust") + " " +
                          std::to_string(int(w.trust(selected, member) * 100)),
                      13, hex(0xa5bfc4)) +
              8;
        y = ui.wrap(x, y, width,
                    t("household.shortage") + " " +
                        std::to_string(w.householdMealDeficit(selected)),
                    13, hex(0xc1cbb7)) +
            12;
        if (ui.button("leaveHousehold", {x, y, width, 32}, t("household.leave")))
          act([&] { w.leaveHousehold(selected); });
        y += 40;
      }
      if (group != none) {
        y = ui.wrap(x, y, width, t("coord.title"), 15, hex(0xc1cbb7)) + 10;
        y = ui.wrap(x, y, width, t("coord.explain"), 12, hex(0x8da5aa)) + 12;
        const bool control = selected == w.player || w.config.mode == Mode::Cheat;
        if (control)
          for (auto kind : {ItemKind::Food, ItemKind::Medicine, ItemKind::Clothes}) {
            if (ui.button("coordRequest" + std::to_string(int(kind)), {x, y, width, 30},
                          t("coord.ask") + " · " + t(itemLabel(kind))))
              act([&] { w.requestHouseholdSupply(selected, kind); });
            y += 38;
          }
        auto board = w.householdSupplyIndex.find(group);
        int shown = 0;
        if (board != w.householdSupplyIndex.end())
          for (auto it = board->second.rbegin(); it != board->second.rend() && shown < 12; ++it) {
            Id id = *it;
            if (!w.householdSupplyVisible(selected, id))
              continue;
            const auto &s = w.householdSupplies[id];
            ++shown;
            y = ui.wrap(x, y, width,
                        w.displayName(s.recipient, locale.language) + " · " + t(itemLabel(s.kind)) +
                            " · " + t(s.reason),
                        12, hex(0xb9c6c4)) +
                8;
            if (s.buyer != none)
              y = ui.wrap(x, y, width,
                          w.displayName(s.buyer, locale.language) + " · " + t("coord.spent") + " " +
                              preciseMoney(s.spent) + " / " + preciseMoney(s.budget),
                          12, hex(0x8da5aa)) +
                  8;
            if (control && w.householdSupplyActive(id)) {
              if (s.state == SupplyState::Requested && s.recipient != selected) {
                if (ui.button("coordTake" + std::to_string(id), {x, y, width, 30},
                              t("coord.volunteer") + " · " + preciseMoney(5000)))
                  act([&] {
                    w.volunteerHouseholdSupply(selected, id);
                    w.advanceHouseholdSupply(selected);
                    paused = false;
                  });
                y += 38;
              } else if (s.buyer == selected) {
                if (ui.button("coordContinue" + std::to_string(id), {x, y, width, 30},
                              t("coord.continue")))
                  act([&] {
                    w.advanceHouseholdSupply(selected);
                    paused = false;
                  });
                y += 38;
              }
              if (s.buyer == selected || s.recipient == selected ||
                  (s.item != none && w.items[s.item].owner == r.account)) {
                if (ui.button("coordCancel" + std::to_string(id), {x, y, width, 30},
                              t("coord.cancel")))
                  act([&] { w.cancelHouseholdSupply(selected, id); });
                y += 38;
              }
            }
          }
        if (!shown)
          y = ui.wrap(x, y, width, t("coord.empty"), 12, hex(0x8da5aa)) + 10;
        for (const auto &[child, carer] : w.households[group].dependents)
          y = ui.wrap(x, y, width,
                      w.displayName(carer, locale.language) + " · " + t("coord.caregiver") + " · " +
                          w.displayName(child, locale.language),
                      12, hex(0xa5bfc4)) +
              8;
        if (control && r.age >= 18)
          for (Id child : w.knownContacts(selected))
            if (w.residents[child].age < 18 && w.householdOf(child) == none &&
                w.near(selected, w.position(child), 2.5f)) {
              if (ui.button("coordDependent" + std::to_string(child), {x, y, width, 30},
                            t("coord.care_for") + " · " + w.displayName(child, locale.language)))
                act([&] { w.addHouseholdDependent(selected, child); });
              y += 38;
            }
      }
      y = ui.wrap(x, y, width, t("household.explain"), 12, hex(0x8da5aa)) + 12;
      y = ui.wrap(x, y, width, t("autonomy.explain"), 12, hex(0x8da5aa)) + 20;
    }
    if (ui.button("openHistory", {x, y, width, 34}, t("history.title")))
      openHistory();
    y += 43;
    behaviorAnchor = y - lifeStart;
    if (ui.button("behaviorOpen", {x, y, width, 34}, t("choice.title"))) {
      behaviorOpen = !behaviorOpen;
      scrollOffset = behaviorOpen ? behaviorAnchor : 0;
    }
    y += 43;
    if (behaviorOpen) {
      const auto &p = r.personality;
      for (const auto &[key, value] :
           std::array<std::pair<const char *, float>, 4>{{{"choice.generosity", p.generosity},
                                                          {"choice.morality", p.conscience},
                                                          {"choice.courage", p.courage},
                                                          {"choice.sociability", p.sociability}}}) {
        y = ui.wrap(x, y, width, t(key) + " · " + std::to_string(int(value * 100)), 13,
                    hex(0xa9bdbe)) +
            8;
      }
      auto decisions = w.socialChoices.find(selected);
      if (decisions == w.socialChoices.end() || decisions->second.empty())
        y = ui.wrap(x, y, width, t("choice.empty"), 13, hex(0x9bb0b3)) + 12;
      else {
        static const char *kinds[] = {"choice.help", "choice.share", "choice.theft",
                                      "choice.report", "choice.surrender"};
        int shown = 0;
        for (auto it = decisions->second.rbegin(); it != decisions->second.rend() && shown < 4;
             ++it, ++shown) {
          std::string label = timeLabel(it->time) + " · " + t(kinds[int(it->kind)]) + " · " +
                              t(it->willing ? "choice.yes" : "choice.no");
          if (it->other != none)
            label += " · " + w.displayName(it->other, locale.language);
          y = ui.wrap(x, y, width, label, 13, hex(0xc0d4c5)) + 7;
          y = ui.wrap(x, y, width, t(it->reason), 12, hex(0x9bb0b3)) + 15;
        }
      }
      y = ui.wrap(x, y, width, t("choice.explain"), 12, hex(0x8da5aa)) + 20;
    }
    if (ui.button("informationScreen", {x, y, width, 36}, t("info.title"))) {
      informationScreen = true;
      scrollOffset = 0;
    }
    y += 44;
    if (ui.button("estateScreen", {x, y, width, 36}, t("estate.title"))) {
      estateScreen = true;
      nextEstateList = 0;
      personalHeir = w.personalHeirs.contains(selected)
                         ? std::to_string(w.personalHeirs.at(selected) + 1)
                         : "-1";
      scrollOffset = 0;
    }
    y += 44;
    if (ui.button("storageScreen", {x, y, width, 36}, t("storage.title"))) {
      storageScreen = true;
      scrollOffset = 0;
      selectedStorage = none;
    }
    y += 44;
    if (ui.button("educationOpen", {x, y, width, 36}, t("education.title"))) {
      educationOpen = true;
      scrollOffset = 0;
    }
    y += 44;
    for (Id item : r.items)
      if (!w.items[item].consumed && w.items[item].carrier == selected &&
          (w.items[item].kind == ItemKind::Food || w.items[item].kind == ItemKind::Medicine)) {
        if (ui.button("consume" + std::to_string(item), {x, y, width, 34},
                      t(w.items[item].kind == ItemKind::Food ? "life.eat" : "life.medicine")))
          act([&] { w.consumeItem(selected, item); });
        y += 42;
        break;
      }
    if (r.queuedAt != none && w.facilities[r.queuedAt].kind == FacilityKind::Washbasin) {
      const auto &basin = w.facilities[r.queuedAt];
      auto service = std::find_if(basin.serving.begin(), basin.serving.end(),
                                  [&](const Service &s) { return s.resident == selected; });
      std::string state;
      if (service != basin.serving.end())
        state =
            service->until < 0
                ? t("wash.paused")
                : t("wash.remaining") + " " +
                      std::to_string(int(std::ceil(std::max(0., service->until - w.time) / 60))) +
                      " " + t("personal.minutes");
      else {
        auto place = std::find(basin.queue.begin(), basin.queue.end(), selected);
        state = t("wash.waiting") + " " + std::to_string(place - basin.queue.begin() + 1);
      }
      y = ui.wrap(x, y, width, state, 14, hex(0xa5cbb9)) + 16;
      if (ui.button("cancelWashing", {x, y, width, 34}, t("wash.cancel")))
        act([&] { w.leaveQueue(selected); });
      y += 44;
      y = ui.wrap(x, y, width, t("wash.info"), 12, hex(0x8da5aa)) + 20;
    }
    if (w.personalUses.contains(selected)) {
      const auto &use = w.personalUses.at(selected);
      ui.text(x, y,
              t(itemLabel(w.items[use.item].kind)) + " · " +
                  std::to_string(int(std::ceil(use.remaining / 60))) + " " + t("personal.minutes"),
              14, hex(0xa5cbb9));
      y += 30;
      if (ui.button("stopPersonalUse", {x, y, width, 34}, t("personal.stop")))
        w.stopPersonalUse(selected);
      y += 44;
    } else {
      for (Id item : r.items) {
        const auto &object = w.items[item];
        if (!object.consumed && object.carrier == selected &&
            (object.kind == ItemKind::Fan || object.kind == ItemKind::Tableware ||
             object.kind == ItemKind::RiceCooker)) {
          if (ui.button("personalItem" + std::to_string(item), {x, y, width, 34},
                        t("personal.use") + " · " + t(itemLabel(object.kind))))
            act([&] {
              w.usePersonalItem(selected, item);
              paused = false;
            });
          y += 42;
        }
      }
    }
    auto dirtyTools = w.washableItems(selected);
    if (!dirtyTools.empty()) {
      ui.text(x, y, t("wash.tools") + " " + std::to_string(dirtyTools.size()), 13, hex(0xa5bfc4));
      y += 26;
      for (Id item : dirtyTools) {
        y = ui.wrap(x, y, width,
                    t(itemLabel(w.items[item].kind)) + " · " + t("wash.cleanliness") + " " +
                        std::to_string(int(w.items[item].cleanliness * 100)) + "%",
                    12, hex(w.items[item].cleanliness < .25f ? 0xd6a66d : 0xa5bfc4)) +
            8;
      }
      if (ui.button("seekWashbasin", {x, y, width, 36}, t("wash.find")))
        act([&] {
          w.seekWashbasin(selected);
          paused = false;
        });
      y += 44;
      y = ui.wrap(x, y, width, t("wash.info"), 12, hex(0x8da5aa)) + 20;
    }
    Id nearby = none;
    for (const auto &other : w.residents)
      if (other.id != selected && other.alive && other.present &&
          w.near(selected, w.position(other.id), 1.5f)) {
        nearby = other.id;
        break;
      }
    if (nearby != none) {
      ui.text(x, y, w.displayName(nearby, locale.language), 14, hex(0xb2c1bd));
      y += 25;
      ui.text(x, y, t("talk.trust") + " " + std::to_string(int(w.trust(selected, nearby) * 100)),
              13, hex(0xa5bcae));
      y += 27;
      y = ui.wrap(x, y, width, t(relationshipLabel(w.relationshipStatus(selected, nearby))), 13,
                  hex(0xb9c9bd)) +
          10;
      auto memories = w.relationshipHistory(selected, nearby);
      int shown = 0;
      for (auto it = memories.rbegin(); it != memories.rend() && shown < 3; ++it, ++shown) {
        const auto &memory = *it;
        float change = selected < nearby ? memory.changeA : memory.changeB;
        std::string effect =
            (change >= 0 ? "+" : "") + std::to_string(int(std::round(change * 100)));
        y = ui.wrap(x, y, width,
                    timeLabel(memory.time) + " · " + w.displayName(memory.actor, locale.language) +
                        " · " + t(encounterLabel(memory.kind)) + " · " + t("social.regard") + " " +
                        effect,
                    12, hex(change < 0 ? 0xd3a39a : 0x9abcb1)) +
            10;
      }
      if (ui.button("nearbyHistory", {x, y, width, 30}, t("history.full")))
        openHistory(nearby);
      y += 38;
      for (int topic = 0; topic < 6; ++topic) {
        if (ui.button("talk" + std::to_string(topic), {x, y, width, 30},
                      t("talk.topic" + std::to_string(topic))))
          act([&] { notify(t(w.talk(selected, nearby, topic))); });
        y += 38;
      }
      for (int kind = 0; kind < 6; ++kind) {
        if (ui.button("askInformation" + std::to_string(kind), {x, y, width, 30},
                      t("info.ask") + " · " + informationKindLabel(InformationKind(kind))))
          act([&] { w.shareLatestInformation(nearby, selected, InformationKind(kind)); });
        y += 38;
      }
      if (w.householdOf(selected) != none && w.householdOf(nearby) == none) {
        if (ui.button("inviteHousehold", {x, y, width, 32}, t("household.invite")))
          act([&] { w.inviteHousehold(selected, nearby); });
        y += 40;
      }
      if (w.custodyRecords.contains(nearby) && w.custodyRecords.at(nearby).active) {
        if (ui.button("freePrisoner", {x, y, width, 32}, t("security.rescue")))
          act([&] {
            w.startPrisonRescue(selected, nearby);
            paused = false;
          });
        y += 40;
        y = ui.wrap(x, y, width, t("security.rescue_warning"), 12, hex(0xe5bd8c)) + 12;
      }
      if (ui.button("punchNearby", {x, y, width / 2 - 5, 34}, t("combat.attack")))
        act([&] {
          w.attack(selected, nearby, false);
          paused = false;
        });
      if (ui.button("yieldNearby", {x + width / 2 + 5, y, width / 2 - 5, 34}, t("combat.yield")))
        act([&] { w.surrender(selected); });
      y += 42;
      if (ui.button("shoveNearby", {x, y, width, 32}, t("action.shove")))
        act([&] {
          w.shove(selected, nearby);
          paused = false;
        });
      y += 40;
      if (w.hasGun(selected)) {
        if (ui.button("shootNearby", {x, y, width, 32}, t("combat.shoot")))
          act([&] {
            w.shoot(selected, nearby);
            paused = false;
          });
        y += 40;
      }
      if (ui.button("lethalNearby", {x, y, width, 32},
                    t(lethalConfirm == nearby ? "combat.confirm_lethal" : "combat.lethal"))) {
        if (lethalConfirm == nearby)
          act([&] {
            w.attack(selected, nearby, true);
            lethalConfirm = none;
            paused = false;
          });
        else
          lethalConfirm = nearby;
      }
      y += 40;
      if (ui.button("stealNearby", {x, y, width, 32}, t("crime.attempt")))
        act([&] {
          Id item = none;
          for (Id candidate : w.residents[nearby].items)
            if (candidate != w.residents[nearby].outfit && w.items[candidate].carrier == nearby &&
                w.items[candidate].order == none) {
              item = candidate;
              break;
            }
          if (item == none)
            throw std::runtime_error("No loose item is within reach");
          w.stealItem(selected, nearby, item);
        });
      y += 42;
    }
    if (r.queuedAt != none && r.activity == Activity::Queuing) {
      if (ui.button("cut", {x, y, width, 36}, t("action.cut")))
        act([&] { w.cutQueue(selected, r.queuedAt); });
      y += 44;
    }
    if (ui.button("cancel", {x, y, width, 34}, t("action.cancel")))
      act([&] {
        if (r.lift != none || r.medicalDuty != none || r.ambulance != none || r.carriedBy != none ||
            r.activity == Activity::Jailed || r.activity == Activity::Escorted || r.surrendered)
          throw std::runtime_error("Cannot cancel custody or surrender");
        w.cancelLift(selected);
        w.clockOut(selected);
        w.leaveQueue(selected);
        r.pos = r.activity == Activity::Sleeping ? w.accessible(w.position(selected))
                                                 : w.position(selected);
        w.crowd.erase(selected);
        r.route.clear();
        ++r.routeVersion;
        r.activity = Activity::Idle;
        r.task = TaskKind::None;
      });
    y += 44;
    if (w.config.mode == Mode::Cheat) {
      if (ui.button("cash", {x, y, width, 34}, t("action.cheat_cash")))
        act([&] { w.pay(0, r.account, 1000000, "cheat-grant"); });
      y += 44;
      if (ui.button("cheatControls", {x, y, width, 34}, t("cheat.controls")))
        cheatOpen = !cheatOpen;
      y += 44;
      if (cheatOpen) {
        static const std::array<const char *, 10> stats = {
            "health",  "hunger",  "thirst",   "energy",     "happiness",
            "hygiene", "bladder", "strength", "aggression", "cash"};
        if (ui.button("cheatPrevious", {x, y, 32, 34}, "‹"))
          cheatStat = (cheatStat + 9) % 10;
        ui.text(x + 40, y + 8, t(std::string("cheat.") + stats[cheatStat]), 13, hex(0xa5cbb9));
        if (ui.button("cheatNext", {x + width - 32, y, 32, 34}, "›"))
          cheatStat = (cheatStat + 1) % 10;
        y += 42;
        ui.input("cheatValue", {x, y, width - 84, 36}, cheatValue, true);
        if (ui.button("cheatApply", {x + width - 78, y, 78, 36}, t("cheat.apply")))
          act([&] { w.cheatResident(selected, stats[cheatStat], std::stod(cheatValue)); });
        y += 44;
        if (ui.button("cheatAuto", {x, y, width, 34},
                      t(r.automatic ? "cheat.manual" : "cheat.autopilot")))
          r.automatic = !r.automatic;
        y += 44;
      }
      ui.input("inspectid", {x, y, width - 92, 36}, inspectId, true);
      if (ui.button("inspect", {x + width - 84, y, 84, 36}, "→"))
        act([&] {
          Id id = std::stoi(inspectId) - 1;
          (void)w.residents.at(id);
          bool possessed = firstPerson;
          if (possessed)
            setFirstPerson(false);
          selected = id;
          currentFloor = int(w.position(id).y / 3);
          cameraFocus = w.position(id);
          observerHeight = 0;
          body.position = w.position(id);
          if (possessed)
            setFirstPerson(true);
        });
      y += 44;
    }
    if (ui.button("exit", {x, y, width, 34},
                  t(exitConfirm ? "action.confirm_exit" : "action.exit"))) {
      if (exitConfirm)
        act([&] { w.depart(w.player); });
      else {
        exitConfirm = true;
        act([&] { w.travel(w.player, w.layout(0).entrance(), TaskKind::None, none); });
      }
    }
    return y;
  }
  void setFirstPerson(bool value) {
    if (firstPerson && !value && world) {
      cameraFocus = world->position(selected);
      currentFloor = std::clamp(int(cameraFocus.y / 3), 0, world->config.floors - 1);
      observerHeight = 0;
      distance = std::clamp(distance, 8.f, 80.f);
    }
    firstPerson = value;
    if (value)
      cameraResident = none;
    if (world && selected != world->player && world->config.mode == Mode::Cheat)
      world->residents[selected].automatic = !value;
    if (!value) {
      mouseLocked = false;
      glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    } else if (world) {
      speed = 1;
      body.position = world->position(selected);
      currentFloor = std::clamp(int(body.position.y / 3), 0, world->config.floors - 1);
    }
  }
  void openNetwork() {
    if (!world)
      return;
    if (world->hasDevice(selected) || world->residents[selected].vehicle != none) {
      if (!world->hasDevice(selected))
        networkTab = 4; // Local vehicle controls do not require a personal internet device.
      phone = true;
      mouseLocked = false;
      glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
      ui.blur();
    } else
      notify(t("network.offline"));
  }
  Vec3 facilityApproach(const Facility &f) const {
    if (f.kind == FacilityKind::Elevator)
      return world->liftDoor(currentFloor);
    if (f.kind == FacilityKind::Ramp || f.kind == FacilityKind::FreightLift) {
      for (const auto &road : world->roads)
        if (road.facility == f.id) {
          int floor = currentFloor == road.to ? road.to : road.from;
          return {road.pos.x + road.width / 2 + 1.3f, floor * 3.f,
                  road.pos.z + (road.kind == RoadKind::Ramp ? (floor == road.to ? road.length : 0.f)
                                                            : -road.length / 2 - 1.f)};
        }
    }
    if (f.kind == FacilityKind::Dealership)
      return f.pos + Vec3{1.5f, 0, -2.f};
    if (!f.queue.empty() && f.kind != FacilityKind::Terminal && f.kind != FacilityKind::Office &&
        f.kind != FacilityKind::Reception && f.kind != FacilityKind::Jail &&
        f.kind != FacilityKind::Workshop && f.kind != FacilityKind::Parking &&
        f.kind != FacilityKind::Morgue && f.kind != FacilityKind::Crematorium &&
        f.kind != FacilityKind::FireStation) {
      try {
        return world->serviceApproach(f.id);
      } catch (const std::runtime_error &) {
      }
    }
    return f.pos;
  }
  float facilityPanel(float x, float y, float width) {
    auto &w = *world;
    ui.text(x, y, t("facility.nearby"), 23, hex(0xe2e7df));
    y += 46;
    std::vector<Id> ordered;
    for (auto &f : w.facilities)
      if (std::abs(f.floor - currentFloor) <= 5 ||
          ((f.kind == FacilityKind::Elevator || f.kind == FacilityKind::Ramp ||
            f.kind == FacilityKind::FreightLift) &&
           std::find(f.stops.begin(), f.stops.end(), currentFloor) != f.stops.end()))
        ordered.push_back(f.id);
    std::stable_sort(ordered.begin(), ordered.end(), [&](Id a, Id b) {
      return std::abs(w.facilities[a].floor - currentFloor) <
             std::abs(w.facilities[b].floor - currentFloor);
    });
    for (Id fid : ordered)
      if (auto &f = w.facilities[fid]; true) {
        ui.fill({x, y, width, 135}, hex(0x1b2c32), 6);
        ui.text(x + 12, y + 12, t(facilityKey(f.kind)), 16, hex(0xe0e6de));
        ui.text(x + 12, y + 39,
                t("status.floor") + " " + std::to_string(f.floor + 1) + " · " +
                    std::to_string(f.queue.size()) + " " + t("facility.queue"),
                12, hex(0x8da5aa));
        ui.text(x + 12, y + 69, money(f.price), 15, hex(0xa5cbb9));
        if (ui.button("visit" + std::to_string(f.id), {x + width - 110, y + 62, 98, 30},
                      t("action.walk")))
          act([&] {
            if (f.kind == FacilityKind::Jail || f.kind == FacilityKind::Elevator ||
                f.kind == FacilityKind::Dealership || f.kind == FacilityKind::Ramp ||
                f.kind == FacilityKind::FreightLift) {
              w.travel(w.player, facilityApproach(f), TaskKind::None, none);
            } else if (f.kind == FacilityKind::Terminal || f.kind == FacilityKind::Office ||
                       f.kind == FacilityKind::Shop || f.kind == FacilityKind::Jail ||
                       f.kind == FacilityKind::Workshop || f.kind == FacilityKind::Dealership ||
                       f.kind == FacilityKind::Parking || f.kind == FacilityKind::Ramp ||
                       f.kind == FacilityKind::FreightLift || f.kind == FacilityKind::Reception ||
                       f.kind == FacilityKind::Morgue || f.kind == FacilityKind::Crematorium ||
                       f.kind == FacilityKind::FireStation)
              w.travel(w.player, facilityApproach(f), TaskKind::Work, f.id);
            else
              w.travel(w.player, f.pos, TaskKind::Service, f.id);
            paused = false;
          });
        ui.text(x + 12, y + 106,
                t(w.availability(f.id)) + " · " +
                    (f.staffNeeded ? std::to_string(w.staffOnDuty(f.id)) + "/" +
                                         std::to_string(f.staffNeeded) + " " + t("facility.staff")
                                   : t("facility.self_service")),
                11, hex(w.operational(f.id) ? 0x9ec4a2 : 0xd6a66d));
        y += 147;
        if (f.kind == FacilityKind::Washbasin)
          y = ui.wrap(x + 8, y, width - 16, t("wash.info"), 12, hex(0x9eb6bc)) + 18;
        if (f.kind == FacilityKind::Elevator) {
          Id cabin = none;
          for (auto &l : w.lifts)
            if (l.facility == f.id)
              cabin = l.id;
          if (cabin != none) {
            ui.text(x, y,
                    t("lift.cabin") + " " + std::to_string(int(w.liftHeight(cabin) / 3) + 1) +
                        " · " + std::to_string(w.lifts[cabin].calls.size()) + " " +
                        t("facility.queue"),
                    13, hex(0xb4bfa8));
            y += 28;
            for (std::size_t n = 0; n < f.stops.size(); ++n) {
              int stop = f.stops[n];
              if (ui.button("liftStop" + std::to_string(f.id) + "_" + std::to_string(stop),
                            {x + float(n % 2) * (width / 2 + 4), y, width / 2 - 4, 30},
                            t("status.floor") + " " + std::to_string(stop + 1)))
                act([&] {
                  w.goByLift(selected, cabin, stop);
                  paused = false;
                });
              if (n % 2 == 1 || n + 1 == f.stops.size())
                y += 38;
            }
            if (ui.button("liftPlan" + std::to_string(f.id), {x, y, width, 32},
                          t("lift.subscribe") + " · " + money(f.subscriptionPrice)))
              act([&] { w.subscribeLift(selected, f.id); });
            y += 42;
          }
        }
      }
    return y;
  }
  std::string shareholderName(Id account) {
    auto &w = *world;
    Id firm = w.companyForAccount(account);
    if (firm != none)
      return w.companies[firm].name;
    auto it = w.equityPeople.find(account);
    return it == w.equityPeople.end() ? w.accounts[account].name
                                      : w.displayName(it->second, locale.language);
  }
  float companyEquityPanel(float x, float y, float width, Id cid) {
    auto &w = *world;
    auto &c = w.companies[cid];
    Id actor = w.player;
    bool director = w.directsCompany(actor, cid, true);
    y = ui.wrap(x, y, width, t("capital.intro"), 13, hex(0xa9bdbe)) + 16;
    y = ui.wrap(x, y, width,
                t("capital.holding") + " · " + std::to_string(w.heldShares(actor, cid)) +
                    " / 10,000",
                16, hex(0xa5cbb9)) +
        12;
    y = ui.wrap(x, y, width, t("capital.value") + " · " + money(w.companyValue(cid)), 13,
                hex(0xb1c3c6)) +
        12;
    if (c.parent != none)
      y = ui.wrap(x, y, width, t("capital.parent") + " · " + w.companies[c.parent].name, 14,
                  hex(0xb1c3c6)) +
          12;
    int holders = 0;
    for (auto [account, units] : c.shares)
      if (++holders <= 12)
        y = ui.wrap(x, y, width,
                    shareholderName(account) + " · " + std::to_string(units) + " / 10,000", 13,
                    hex(0xb1c3c6)) +
            8;
    if (ui.button("capitalListTerms", {x, y, width, 32}, t("capital.offer_terms")))
      capitalTerms = !capitalTerms;
    y += 42;
    if (capitalTerms) {
      ui.text(x, y, t("capital.quantity_price"), 13, hex(0xa5cbb9));
      y += 25;
      ui.input("shareUnits", {x, y, width / 2 - 5, 32}, shareUnits, true);
      ui.input("sharePrice", {x + width / 2 + 5, y, width / 2 - 5, 32}, sharePrice, true);
      y += 42;
      if (ui.button("capitalPrimary", {x, y, width, 32},
                    t(capitalPrimary ? "capital.primary" : "capital.secondary")))
        capitalPrimary = !capitalPrimary;
      y += 40;
      if (ui.button("offerCompanyShares", {x, y, width, 32}, t("capital.list")))
        act([&] {
          w.listShares(actor, cid, std::stoi(shareUnits), std::stoll(sharePrice), capitalPrimary);
        });
      y += 42;
    }
    bool offered = false;
    for (const auto &o : w.shareOffers)
      if (o.company == cid && o.active) {
        offered = true;
        y = ui.wrap(x, y, width,
                    shareholderName(o.seller) + " · " + std::to_string(o.units) + " × " +
                        preciseMoney(o.unitPrice) + " · " +
                        t(o.capital ? "capital.primary" : "capital.secondary"),
                    13, hex(0xd1c4a7)) +
            9;
        if (w.controlsAccount(actor, o.seller)) {
          if (ui.button("cancelShare" + std::to_string(o.id), {x, y, width, 32},
                        t("action.cancel")))
            act([&] { w.cancelShareOffer(actor, o.id); });
        } else if (ui.button("buyShare" + std::to_string(o.id), {x, y, width, 32},
                             t("capital.buy") + " " + std::to_string(std::min(100, o.units)) +
                                 " · " + money(o.unitPrice * std::min(100, o.units))))
          act([&] { w.buyShares(actor, o.id, std::min(100, o.units)); });
        y += 43;
      }
    if (!offered)
      y = ui.wrap(x, y, width, t("capital.no_offer"), 13, hex(0x95aaad)) + 14;
    y = ui.wrap(x, y, width, t("capital.buyout_info"), 13, hex(0xa9bdbe)) + 14;
    if (director) {
      ui.text(x, y, t("capital.target_price"), 13, hex(0xa5cbb9));
      y += 25;
      ui.input("acquisitionTarget", {x, y, width / 2 - 5, 32}, acquisitionTarget, true);
      ui.input("acquisitionPrice", {x + width / 2 + 5, y, width / 2 - 5, 32}, acquisitionPrice,
               true);
      y += 42;
      if (ui.button("acquireCompany", {x, y, width, 32}, t("capital.propose")))
        act([&] {
          w.proposeAcquisition(actor, cid, std::stoi(acquisitionTarget),
                               std::stoll(acquisitionPrice));
        });
      y += 42;
    }
    for (const auto &a : w.acquisitions)
      if ((a.buyer == cid || a.target == cid) && a.state == AcquisitionState::Pending) {
        y = ui.wrap(x, y, width,
                    w.companies[a.buyer].name + " → " + w.companies[a.target].name + " · " +
                        money(a.price),
                    14, hex(0xd5bd88)) +
            10;
        int yes = 0, no = 0;
        for (auto [account, units] : w.companies[a.target].shares)
          if (a.ballots.contains(account)) {
            if (a.ballots.at(account))
              yes += units;
            else
              no += units;
          }
        y = ui.wrap(x, y, width,
                    t("capital.votes") + " " + std::to_string(yes) + " / " + std::to_string(no) +
                        " · " + t("capital.expires") + " " + timeLabel(a.expires),
                    12, hex(0xa9bdbe)) +
            12;
        if (ui.button("approveAcq" + std::to_string(a.id), {x, y, width / 2 - 5, 32},
                      t("capital.approve")))
          act([&] { w.voteAcquisition(actor, a.id, true); });
        if (ui.button("rejectAcq" + std::to_string(a.id), {x + width / 2 + 5, y, width / 2 - 5, 32},
                      t("capital.reject")))
          act([&] { w.voteAcquisition(actor, a.id, false); });
        y += 42;
        if (w.directsCompany(actor, a.buyer, true)) {
          if (ui.button("cancelAcq" + std::to_string(a.id), {x, y, width, 32},
                        t("capital.cancel_bid")))
            act([&] { w.cancelAcquisition(actor, a.id); });
          y += 42;
        }
      }
    for (const auto &project : w.projects)
      if (project.newConstruction && project.state != ProjectState::Completed &&
          w.facilities[project.facility].owner == c.account) {
        y = ui.wrap(x, y, width,
                    t("capital.constructing") + " · " + t("status.floor") + " " +
                        std::to_string(w.facilities[project.facility].floor + 1) + " · " +
                        money(project.budget),
                    14, hex(0xd5bd88)) +
            9;
        y = ui.wrap(x, y, width,
                    t(project.materialsDelivered ? "capital.materials_delivered"
                                                 : "capital.materials_waiting"),
                    13, hex(0xa9bdbe)) +
            12;
      }
    if (director) {
      y = ui.wrap(x, y, width, t("capital.expansion_info"), 13, hex(0xa9bdbe)) + 14;
      if (ui.button("companyAutoExpand", {x, y, width, 32},
                    t(c.autoExpand ? "capital.auto_on" : "capital.auto_off")))
        act([&] { w.setCompanyExpansion(actor, cid, !c.autoExpand); });
      y += 42;
      if (ui.button("companyExpandNow", {x, y, width, 32}, t("capital.expand")))
        act([&] { w.expandCompany(actor, cid); });
      y += 42;
    }
    y = ui.wrap(x, y, width, t("capital.heir_info"), 13, hex(0xa9bdbe)) + 14;
    ui.input("equityHeir", {x, y, width / 2 - 5, 32}, equityHeir, true);
    if (ui.button("setEquityHeir", {x + width / 2 + 5, y, width / 2 - 5, 32},
                  t("capital.nominate")))
      act([&] { w.nominateEquityHeir(actor, std::stoi(equityHeir)); });
    y += 44;
    if (w.equityHeirs.contains(actor))
      y = ui.wrap(x, y, width,
                  t("capital.heir") + " · " +
                      w.displayName(w.equityHeirs.at(actor), locale.language),
                  13, hex(0xa5cbb9)) +
          15;
    return y;
  }
  float companyPanel(float x, float y, float width) {
    auto &w = *world;
    ui.text(x, y, t("company.title"), 23, hex(0xe1e7df));
    y += 37;
    if (ui.button("companyBack", {x, y, width, 30}, t("company.back"))) {
      companyScreen = false;
      scrollOffset = 0;
    }
    y += 40;
    y = ui.wrap(x, y, width, t("company.desc"), 13, hex(0x95aaad)) + 14;
    ui.text(x, y, t("company.name"), 12, hex(0x95aaad));
    y += 22;
    ui.input("companyName", {x, y, width, 33}, companyName);
    y += 41;
    if (ui.button("companyFound", {x, y, width, 33}, t("company.found") + " · " + money(30000)))
      act([&] {
        selectedCompany = w.foundCompany(
            w.player, companyName.empty() ? t("company.default_name") : companyName, 30000);
        nextCompanyStats = 0;
        companyPage = 0;
      });
    y += 47;
    if (ui.button("browseCompanies", {x, y, width, 31},
                  t(companyMarket ? "capital.mine" : "capital.market"))) {
      companyMarket = !companyMarket;
      companyMarketPage = 0;
    }
    y += 40;
    std::vector<Id> visibleCompanies;
    for (const auto &c : w.companies)
      if (companyMarket || w.directsCompany(w.player, c.id) ||
          c.account == w.residents[w.player].employer || w.heldShares(w.player, c.id) > 0)
        visibleCompanies.push_back(c.id);
    companyMarketPage =
        std::clamp(companyMarketPage, 0, std::max(0, (int(visibleCompanies.size()) - 1) / 8));
    for (int n = companyMarketPage * 8;
         n < std::min(int(visibleCompanies.size()), companyMarketPage * 8 + 8); ++n) {
      const auto &c = w.companies[visibleCompanies[n]];
      if (ui.button("companySelect" + std::to_string(c.id), {x, y, width, 31},
                    "#" + std::to_string(c.id) + " · " + c.name, selectedCompany == c.id)) {
        selectedCompany = c.id;
        companyPage = 0;
        nextCompanyStats = 0;
      }
      y += 39;
      if (selectedCompany == none)
        selectedCompany = c.id;
    }
    if (visibleCompanies.size() > 8) {
      if (ui.button("capitalMarketPrev", {x, y, width / 2 - 4, 29}, "←"))
        --companyMarketPage;
      if (ui.button("capitalMarketNext", {x + width / 2 + 4, y, width / 2 - 4, 29}, "→"))
        ++companyMarketPage;
      y += 40;
    }
    if (selectedCompany < 0 || std::size_t(selectedCompany) >= w.companies.size())
      return y;
    auto &c = w.companies[selectedCompany];
    bool owner = w.directsCompany(w.player, c.id, true), leads = w.directsCompany(w.player, c.id);
    if (glfwGetTime() >= nextCompanyStats) {
      reservedCompanyCash = w.companyReserve(c.id);
      nextCompanyStats = glfwGetTime() + 1;
    }
    y += 10;
    ui.text(x, y, c.name, 20, hex(0xa5cbb9));
    y += 32;
    for (const auto &[label, value] : std::vector<std::pair<std::string, std::string>>{
             {t("capital.director"), w.displayName(c.owner, locale.language)},
             {t("company.cash"), money(w.accounts[c.account].balance)},
             {t("company.reserve"), money(reservedCompanyCash)},
             {t("company.revenue"), money(c.revenue)},
             {t("company.leader"),
              c.leader == none ? t("company.vacant") : w.displayName(c.leader, locale.language)}})
      y = ui.wrap(x, y, width, label + " · " + value, 14, hex(0xb7c8c4)) + 10;
    if (ui.button("companySection", {x, y, width, 32},
                  t(companyEquity ? "capital.operations" : "capital.ownership"))) {
      companyEquity = !companyEquity;
    }
    y += 43;
    if (companyEquity)
      return companyEquityPanel(x, y, width, c.id);
    if (owner) {
      if (ui.button("companyInvest", {x, y, width / 2 - 4, 32},
                    t("company.invest") + " " + money(10000)))
        act([&] { w.investCompany(w.player, c.id, 10000); });
      if (ui.button("companyDividend", {x + width / 2 + 4, y, width / 2 - 4, 32},
                    t("company.dividend") + " " + money(10000)))
        act([&] { w.companyDividend(w.player, c.id, 10000); });
      y += 44;
    }
    if (owner) {
      if (ui.button("companyBuild", {x, y, width, 32}, t("company.build"))) {
        companyConstruction = true;
        buildKind = int(FacilityKind::Office);
        tab = 4;
        scrollOffset = 0;
      }
      y += 44;
    }
    ui.text(x, y, t("company.workspaces"), 18, hex(0xa5cbb9));
    y += 31;
    for (const auto &f : w.facilities)
      if (!f.demolished && f.kind == FacilityKind::Office &&
          w.operatingAccount(f.id) == c.account) {
        bool leased = w.leasedWorkspaces.contains(f.id);
        y = ui.wrap(x, y, width,
                    t("status.floor") + " " + std::to_string(f.floor + 1) + " · " +
                        t(leased ? "company.leased" : "company.owned") + " · " +
                        std::to_string(f.employees.size()) + " " + t("company.staff"),
                    14, hex(0xc5d0c9)) +
            9;
        if (leased) {
          const auto &l = w.workspaceLeases[w.leasedWorkspaces.at(f.id)];
          y = ui.wrap(x, y, width,
                      t("company.rent") + " " + money(l.dailyRent) + " · " + t("company.arrears") +
                          " " + money(l.arrears),
                      13, hex(0xbdb09b)) +
              8;
          if (owner && ui.button("companyReturn" + std::to_string(f.id), {x, y, width, 31},
                                 t("company.return")))
            act([&] { w.endWorkspaceLease(w.player, l.id); });
          if (owner)
            y += 40;
        } else if (owner) {
          if (ui.button("companyOffer" + std::to_string(f.id), {x, y, width, 31},
                        t(w.workspaceOffers.contains(f.id) ? "company.unlist" : "company.offer")))
            act([&] {
              w.offerWorkspace(w.player, f.id,
                               w.workspaceOffers.contains(f.id) ? 0 : 2500 + f.stations * 500);
            });
          y += 40;
        }
        if (leads) {
          if (ui.button("companyRecruit" + std::to_string(f.id), {x, y, width, 31},
                        t("company.recruit")))
            act([&] {
              for (const auto &candidate : w.residents)
                if (candidate.automatic && candidate.alive && candidate.present &&
                    !candidate.leaving && candidate.role == Role::Unemployed &&
                    std::abs(candidate.home - f.floor) <= 8 && candidate.carrying == none) {
                  w.hireEmployee(w.player, f.id, candidate.id, Role::Programmer,
                                 6 + (f.employees.size() % 3) * 8);
                  return;
                }
              throw std::runtime_error(t("company.no_applicant"));
            });
          y += 40;
        }
        if (leads && ui.button("companyManage" + std::to_string(f.id), {x, y, width, 31},
                               t("company.manage"))) {
          currentFloor = f.floor;
          tab = 4;
          scrollOffset = 0;
        }
        if (leads)
          y += 40;
      }
    ui.text(x, y, t("company.team"), 18, hex(0xa5cbb9));
    y += 32;
    std::vector<Id> team;
    for (const auto &r : w.residents)
      if (r.alive && r.present && r.employer == c.account)
        team.push_back(r.id);
    companyPage =
        std::clamp(companyPage, 0, std::max(0, int(team.size() - (team.empty() ? 0 : 1)) / 8));
    for (int n = companyPage * 8; n < std::min(int(team.size()), companyPage * 8 + 8); ++n) {
      Id worker = team[n];
      const auto &r = w.residents[worker];
      y = ui.wrap(x, y, width, w.displayName(worker, locale.language) + " · " + t(roleKey(r.role)),
                  14, hex(0xd7e0dc)) +
          9;
      int count = c.completed.contains(worker) ? c.completed.at(worker) : 0;
      ui.text(x, y,
              t("company.completed") + " " + std::to_string(count) + " · " + money(r.hourlyWage) +
                  "/h",
              12, hex(0x98aaa6));
      y += 25;
      if (leads) {
        int brief = c.assignments.contains(worker) ? c.assignments.at(worker) : 0;
        if (ui.button("companyRole" + std::to_string(worker), {x, y, width / 2 - 4, 29},
                      t("company.change_role")))
          act([&] {
            w.assignCompanyWork(w.player, c.id, worker,
                                r.role == Role::Programmer    ? Role::VideoEditor
                                : r.role == Role::VideoEditor ? Role::Administrator
                                                              : Role::Programmer,
                                brief);
          });
        if (ui.button("companyBrief" + std::to_string(worker),
                      {x + width / 2 + 4, y, width / 2 - 4, 29},
                      t("company.brief") + " " + std::to_string(brief + 1)))
          act([&] { w.assignCompanyWork(w.player, c.id, worker, r.role, (brief + 1) % 3); });
        y += 37;
        if (owner && c.leader != worker) {
          if (ui.button("companyPromote" + std::to_string(worker), {x, y, width, 29},
                        t("company.promote")))
            act([&] { w.appointTeamLeader(w.player, c.id, worker); });
          y += 37;
        }
      }
      if (leads) {
        if (ui.button("companyDismiss" + std::to_string(worker), {x, y, width, 29},
                      t("company.dismiss")))
          act([&] { w.dismissEmployee(w.player, r.jobSite, worker); });
        y += 37;
      }
      y += 12;
    }
    if (team.size() > 8) {
      if (ui.button("teamPrevious", {x, y, width / 2 - 4, 29}, "←"))
        --companyPage;
      if (ui.button("teamNext", {x + width / 2 + 4, y, width / 2 - 4, 29}, "→"))
        ++companyPage;
      y += 42;
    }
    if (!owner)
      return y;
    ui.text(x, y, t("company.market"), 18, hex(0xa5cbb9));
    y += 32;
    y = ui.wrap(x, y, width, t("company.terms"), 13, hex(0x95aaad)) + 14;
    int shown = 0;
    for (const auto &f : w.facilities)
      if (!f.demolished && f.open && f.kind == FacilityKind::Office &&
          std::abs(f.floor - currentFloor) <= 16 && f.owner != c.account &&
          !w.leasedWorkspaces.contains(f.id) && ++shown <= 12) {
        ui.text(x, y,
                t("status.floor") + " " + std::to_string(f.floor + 1) + " · #" +
                    std::to_string(f.id),
                15, hex(0xc5d0c9));
        y += 28;
        if (w.workspaceOffers.contains(f.id)) {
          Money rent = w.workspaceOffers.at(f.id);
          if (ui.button("companyLease" + std::to_string(f.id), {x, y, width, 32},
                        t("company.lease") + " · " + money(rent) + t("company.per_day")))
            act([&] { w.leaseWorkspace(w.player, c.id, f.id); });
          y += 41;
        }
        if (f.askingPrice > 0 || f.owner == w.residents[w.player].account) {
          if (ui.button("companyBuy" + std::to_string(f.id), {x, y, width, 32},
                        t("company.acquire") + " · " +
                            money(f.owner == w.residents[w.player].account ? 0 : f.askingPrice)))
            act([&] { w.acquireWorkspace(w.player, c.id, f.id); });
          y += 41;
        }
      }
    return y;
  }
  float leadConstructionPanel(float x, float y, float width, CrewContractKind kind, Id id) {
    auto &w = *world;
    Id worker = w.player;
    if (w.constructionRecovery(kind, id))
      return ui.wrap(x, y, width, t("structure.error.replacement_materials"), 13,
                     hex(0xd9a081)) + 10;
    std::string key = std::to_string(int(kind)) + "-" + std::to_string(id);
    auto order = w.constructionSettlement(kind, id);
    if (!order || order->cancelled || order->worker != worker)
      return y;
    Vec3 destination{};
    bool supplied = false;
    bool needsTools = false;
    std::string progress;
    switch (kind) {
    case CrewContractKind::Facility:
      supplied = w.projects[id].supplied();
      destination = w.projectWorkDestination(id);
      break;
    case CrewContractKind::Housing:
      supplied = w.housingWorks[id].supplied;
      destination = w.housingWorkDestination(id);
      break;
    case CrewContractKind::Expansion:
      supplied = w.expansions[id].supplied;
      destination = w.expansionDestination(id);
      break;
    case CrewContractKind::Repair:
      supplied = order->material != none && w.items[order->material].carrier == worker;
      needsTools = supplied && w.constructionTool(worker) == none;
      destination = w.repairDestination(id);
      progress = " · " + std::to_string(int(100 * (1 - w.repairs[id].remaining / 3600))) + "%";
      break;
    }
    const char *stage =
        needsTools ? "structure.collect_tools"
        : supplied ? "build.work_at_site"
        : order->material == none ? "build.workshop_pickup"
        : w.items[order->material].carrier == worker ? "build.carry_to_site"
                                                    : "structure.collect_materials";
    y = ui.wrap(x, y, width, t(stage) + " · " + t("status.floor") + " " +
                                std::to_string(int(std::round(destination.y / 3)) + 1) + progress,
                13, hex(0x9fb4b7)) + 8;
    if (ui.button("walkConstructionLead" + key, {x, y, width, 32}, t("action.walk")))
      act([&] {
        if (kind == CrewContractKind::Facility)
          w.walkToProject(worker, id);
        else
          w.travel(worker, destination, TaskKind::None, none);
        paused = false;
      });
    y += 38;
    if (!w.onShift(worker))
      return ui.wrap(x, y, width, t("structure.error.attend"), 13, hex(0xd9a081)) + 8;
    if ((kind != CrewContractKind::Facility || supplied) &&
        w.near(worker, destination, kind == CrewContractKind::Repair     ? 3
                                    : kind == CrewContractKind::Facility ? 1.8f
                                                                         : 2)) {
      if (ui.button("startConstructionLead" + key, {x, y, width, 32}, t("build.start")))
        act([&] {
          switch (kind) {
          case CrewContractKind::Facility: w.beginProjectWork(worker, id); break;
          case CrewContractKind::Housing: w.beginHousingWork(worker, id); break;
          case CrewContractKind::Expansion: w.beginExpansionWork(worker, id); break;
          case CrewContractKind::Repair: w.beginRepairWork(worker, id); break;
          }
          paused = false;
        });
      y += 38;
    }
    return y;
  }
  float constructionWorkPanel(float x, float y, float width) {
    auto &w = *world;
    Id worker = w.player;
    const auto &r = w.residents[worker];
    struct Posting {
      CrewContractKind kind;
      Id id;
      std::string label;
      int floor;
    };
    std::vector<Posting> available;
    std::optional<Posting> assigned;
    auto add = [&](CrewContractKind kind, Id id, Id lead, std::string label, int floor) {
      if (lead == worker)
        assigned = Posting{kind, id, std::move(label), floor};
      else if (lead == none && !w.constructionRecovery(kind, id))
        available.push_back({kind, id, std::move(label), floor});
    };
    if (r.role == Role::Builder) {
      for (const auto &p : w.projects)
        if (p.state == ProjectState::Funded ||
            (p.state == ProjectState::Working && p.worker == worker)) {
          const auto &f = w.facilities[p.facility];
          add(CrewContractKind::Facility, p.id, p.worker,
              t(p.newConstruction ? "build.new_facility"
                : p.demolition    ? "build.demolition"
                                  : "crew.facility") +
                  " · " + t(facilityKey(f.kind)),
              f.floor);
        }
      for (const auto &p : w.housingWorks)
        if (p.state == ProjectState::Funded ||
            (p.state == ProjectState::Working && p.worker == worker))
          add(CrewContractKind::Housing, p.id, p.worker,
              t(p.kind == HousingWorkKind::AddFloor ? "housing.add_floor"
                : p.kind == HousingWorkKind::RemoveBed ? "housing.remove"
                                                       : "housing.build_bed"),
              p.floor);
      for (const auto &p : w.expansions)
        if (!p.complete && (p.worker == none || p.worker == worker))
          add(CrewContractKind::Expansion, p.id, p.worker, t("crew.expansion"), p.floor);
    } else {
      for (const auto &p : w.repairs)
        if (!p.complete && (p.worker == none || p.worker == worker)) {
          const auto &f = w.facilities[p.facility];
          add(CrewContractKind::Repair, p.id, p.worker,
              t("repair.contract") + " · " + t(facilityKey(f.kind)), f.floor);
        }
    }
    y = ui.wrap(x, y, width, t("build.work_board"), 18, hex(0xa5cbb9)) + 8;
    auto title = [&](const Posting &p) {
      return p.label + " #" + std::to_string(p.id + 1) + " · " + t("status.floor") + " " +
             std::to_string(p.floor + 1);
    };
    if (assigned) {
      y = ui.wrap(x, y, width, title(*assigned), 15, hex(0xe0bc76)) + 8;
      return leadConstructionPanel(x, y, width, assigned->kind, assigned->id) + 14;
    }
    if (w.builderCommitted(worker)) {
      for (const auto &team : w.constructionTeams)
        if (team.work != none && team.members.contains(worker)) {
          if (ui.button("openAssignedStructure", {x, y, width, 32}, t("structure.contract"))) {
            tab = 4;
            structuralOpen = true;
            openStructuralPlan(team.work);
            showStructureImpact = false;
          }
          return y + 44;
        }
      return y + 8;
    }
    if (available.empty())
      return ui.wrap(x, y, width, t("build.no_work"), 13, hex(0x9fb4b7)) + 16;
    constexpr int pageSize = 4;
    if (available.size() > pageSize)
      y = historyPages("constructionWork", constructionWorkPage, available.size(), pageSize, x, y,
                       width);
    else
      constructionWorkPage = 0;
    auto start = std::size_t(constructionWorkPage * pageSize);
    for (std::size_t i = start; i < std::min(start + pageSize, available.size()); ++i) {
      const auto &p = available[i];
      y = ui.wrap(x, y, width, title(p), 14, hex(0xb9cfc4)) + 4;
      auto key = std::to_string(int(p.kind)) + "-" + std::to_string(p.id);
      if (ui.button("acceptConstructionWork" + key, {x, y, width, 32}, t("action.accept")))
        act([&] {
          switch (p.kind) {
          case CrewContractKind::Facility: w.assignBuilder(p.id, worker); break;
          case CrewContractKind::Housing: w.assignHousingWork(worker, p.id); break;
          case CrewContractKind::Expansion: w.assignExpansion(worker, p.id); break;
          case CrewContractKind::Repair: w.assignRepair(worker, p.id); break;
          }
          paused = false;
        });
      y += 39;
    }
    return y + 14;
  }
  float workPanel(float x, float y, float width) {
    if (companyScreen)
      return companyPanel(x, y, width);
    auto &w = *world;
    auto &r = w.residents[w.player];
    if (constructionCrewScreen) {
      if (!ui.button("closeConstructionCrew", {x, y, width, 32}, t("company.back")))
        return constructionTeamsPanel(x, y + 44, width);
      constructionCrewScreen = false;
      scrollOffset = 0;
    }
    ui.text(x, y, t("work.title"), 24, hex(0xe1e7df));
    y += 42;
    y = ui.wrap(x, y, width, t("work.desc"), 14, hex(0x95aaad)) + 20;
    if (ui.button("openCompanies", {x, y, width, 36}, t("company.title"))) {
      companyScreen = true;
      selectedCompany = none;
      nextCompanyStats = 0;
      scrollOffset = 0;
    }
    y += 48;
    if (r.role == Role::Builder) {
      if (ui.button("openConstructionCrew", {x, y, width, 34}, t("structure.team"))) {
        constructionCrewScreen = true;
        scrollOffset = 0;
        for (const auto &team : w.constructionTeams)
          if (team.members.contains(w.player)) {
            selectedTeam = team.id;
            break;
          }
      }
      y += 42;
    }
    if (Id contract = w.crewContractFor(w.player); contract != none) {
      const auto &c = w.crewContracts[contract];
      Id lead = c.kind == CrewContractKind::Facility    ? w.projects[c.work].worker
                : c.kind == CrewContractKind::Housing   ? w.housingWorks[c.work].worker
                : c.kind == CrewContractKind::Expansion ? w.expansions[c.work].worker
                                                        : w.repairs[c.work].worker;
      if (lead != w.player) {
        y = ui.wrap(x, y, width, t("crew.help"), 13, hex(0x9fb4b7)) + 12;
        if (ui.button("jobCrewWalk", {x, y, width, 32}, t("action.walk")))
          act([&] {
            w.travel(w.player, w.crewContractDestination(w.player, contract), TaskKind::CrewWork,
                     contract);
            paused = false;
          });
        y += 40;
        if (ui.button("jobCrewStart", {x, y, width, 32}, t("build.start")))
          act([&] {
            w.beginCrewContractWork(w.player, contract);
            paused = false;
          });
        y += 40;
      }
    }
    if (r.role == Role::Builder || r.role == Role::Repairer)
      y = constructionWorkPanel(x, y, width);
    for (auto role :
         {Role::Courier, Role::Warden, Role::Builder, Role::VideoEditor, Role::Programmer,
          Role::Administrator, Role::Chef, Role::Medic, Role::Vendor, Role::Lifeguard,
          Role::Cleaner, Role::Pilot, Role::Repairer, Role::Firefighter, Role::TowDriver}) {
      auto kind = role == Role::Firefighter ? FacilityKind::FireStation
                  : role == Role::Cleaner   ? FacilityKind::Morgue
                  : role == Role::Pilot     ? FacilityKind::Infirmary
                  : role == Role::Chef      ? FacilityKind::Food
                  : role == Role::Medic     ? FacilityKind::Infirmary
                  : role == Role::Vendor    ? FacilityKind::Shop
                  : role == Role::Lifeguard ? FacilityKind::Pool
                  : role == Role::Courier   ? FacilityKind::Shop
                  : role == Role::Warden    ? FacilityKind::Jail
                  : (role == Role::Builder || role == Role::Repairer || role == Role::TowDriver)
                      ? FacilityKind::Workshop
                      : FacilityKind::Office;
      Id fid = w.nearest(w.player, kind);
      ui.text(x, y, t(roleKey(role)), 16, hex(0xd6dfdb));
      if (fid != none &&
          ui.button("job" + std::to_string(int(role)), {x + width - 105, y - 4, 105, 31},
                    t("action.accept"), false, r.role == role))
        act([&] { w.chooseJob(w.player, role, fid); });
      y += 39;
      if (fid != none) {
        if (ui.button("saveJob" + std::to_string(int(role)), {x, y, width, 29}, t("info.save_job")))
          act([&] { w.observeInformation(w.player, InformationKind::Work, fid); });
        y += 39;
      }
      y += 8;
    }
    y += 10;
    ui.line(x, y, x + width, y, hex(0x34464b));
    y += 22;
    if (r.role == Role::VideoEditor || r.role == Role::Programmer ||
        r.role == Role::Administrator) {
      if (ui.button("videoOpen", {x, y, width, 38},
                    t(r.role == Role::VideoEditor ? "work.video" : "office.open"), true)) {
        networkTab = 3;
        openNetwork();
      }
      y += 48;
      if (ui.button("toOffice", {x, y, width, 36}, t("action.walk")))
        act([&] {
          w.travel(w.player, w.facilities[r.jobSite].pos, TaskKind::Work, r.jobSite);
          paused = false;
        });
    } else if (r.role == Role::Courier) {
      ui.text(x, y, t("work.deliveries"), 18, hex(0xa5cbb9));
      y += 38;
      bool any = false;
      for (auto &o : w.orders)
        if (o.state == OrderState::Waiting || o.courier == w.player) {
          any = true;
          ui.text(x, y,
                  "#" + std::to_string(o.id + 1) + " · " + w.displayName(o.buyer, locale.language),
                  14, hex(0xdce3dd));
          y += 27;
          if (o.state == OrderState::Waiting &&
              ui.button("deliver" + std::to_string(o.id), {x, y, width, 34}, t("action.pickup")))
            act([&] {
              w.assignDelivery(o.id, w.player);
              paused = false;
            });
          else if (o.courier == w.player) {
            ui.text(x, y,
                    t(o.state == OrderState::ToPickup     ? "order.pickup"
                      : o.state == OrderState::ToCustomer ? "order.delivering"
                                                          : "order.delivered"),
                    14, hex(0xa5cbb9));
          }
          y += 48;
        }
      if (!any)
        ui.wrap(x, y, width, t("work.no_orders"), 14, hex(0x91a6a8));
      for (auto &s : w.freight)
        if (!s.waste && !s.finished() && (s.worker == none || s.worker == w.player)) {
          ui.text(x, y,
                  t("business.freight") + " #" + std::to_string(s.id + 1) + " · " +
                      preciseMoney(s.payableFee()),
                  14, hex(0xddc18e));
          y += 27;
          if (s.lostQuantity > 0)
            y = ui.wrap(x, y, width,
                        std::to_string(s.remaining()) + " / " + std::to_string(s.quantity) + " " +
                            t("fire.cargo_remaining"),
                        13, hex(0xe0b18e)) +
                10;
          if (s.readyAt > w.time) {
            ui.text(x, y,
                    t("business.inbound") + " " + std::to_string(int((s.readyAt - w.time) / 60)) +
                        " min",
                    13, hex(0xd6ba81));
            y += 30;
          }
          if (s.worker == none && s.readyAt <= w.time &&
              ui.button("freightTake" + std::to_string(s.id), {x, y, width, 32},
                        t("action.accept")))
            act([&] {
              w.assignFreight(w.player, s.id);
              paused = false;
            });
          if (s.worker == w.player)
            ui.text(x, y,
                    t(s.state == FreightState::Carrying ? "order.delivering" : "order.pickup"), 14,
                    hex(0x9fb6b4));
          y += 42;
        }
    } else if (r.role == Role::Cleaner) {
      for (auto &s : w.freight)
        if (s.waste && !s.finished() && (s.worker == none || s.worker == w.player)) {
          ui.text(x, y,
                  t("business.waste_job") + " #" + std::to_string(s.id + 1) + " · " +
                      preciseMoney(s.payableFee()),
                  14, hex(0xb4c3a3));
          y += 28;
          if (s.lostQuantity > 0)
            y = ui.wrap(x, y, width,
                        std::to_string(s.remaining()) + " / " + std::to_string(s.quantity) + " " +
                            t("fire.cargo_remaining"),
                        13, hex(0xe0b18e)) +
                10;
          if (s.worker == none &&
              ui.button("wasteTake" + std::to_string(s.id), {x, y, width, 32}, t("action.accept")))
            act([&] {
              w.assignFreight(w.player, s.id);
              paused = false;
            });
          if (s.worker == w.player)
            ui.text(x, y,
                    t(s.state == FreightState::Carrying ? "order.delivering" : "order.pickup"), 14,
                    hex(0x9fb6b4));
          y += 42;
        }
      for (Id id = 0; id < Id(w.remains.size()); ++id) {
        auto &b = w.remains[id];
        if (b.cremated || b.lost || w.airborneRemains.contains(id) || b.carrier != none ||
            b.ambulance != none || b.worker != none)
          continue;
        if (b.storage != none && w.facilities[b.storage].kind == FacilityKind::Crematorium)
          continue;
        ui.text(x, y, t("medical.body_task") + " · #" + std::to_string(b.resident + 1), 14,
                hex(0xc7c6b0));
        y += 28;
        if (ui.button("bodyJob" + std::to_string(id), {x, y, width, 34}, t("action.accept")))
          act([&] {
            w.transportBody(w.player, id);
            paused = false;
          });
        y += 44;
      }
    } else if (r.role == Role::Warden) {
      if (ui.button("respond", {x, y, width, 38}, t("action.respond"), true))
        act([&] {
          w.wardenRespond(w.player);
          paused = false;
        });
      y += 50;
      for (auto &c : w.incidents)
        if (c.reported && !c.resolved) {
          ui.text(x, y,
                  "#" + std::to_string(c.id + 1) + " · " +
                      (c.suspect == none ? t("security.unknown")
                                         : w.displayName(c.suspect, locale.language)),
                  14, hex(0xe3b485));
          y += 32;
        }
    }
    return y;
  }
  float housingPanel(float x, float y, float width) {
    auto &w = *world;
    ui.text(x, y, t("housing.title"), 23, hex(0xe2e7df));
    y += 42;
    y = ui.wrap(x, y, width, t("housing.desc"), 14, hex(0x98acaf)) + 22;
    int n = 0;
    for (std::size_t i = 0; i < w.housing.size(); ++i) {
      auto &h = w.housing[i];
      if ((h.floor != currentFloor && h.tenant != w.player) || !h.active)
        continue;
      ++n;
      ui.fill({x, y, width, 125}, hex(0x1b2c32), 6);
      ui.text(x + 12, y + 11,
              t("housing.bed") + " " + std::to_string(h.bed + 1) + " / " + t("status.floor") + " " +
                  std::to_string(h.floor + 1),
              16, hex(0xe1e6dc));
      ui.text(x + 12, y + 40, money(h.rent) + " / " + t("housing.rent"), 13, hex(0x94aaad));
      ui.text(x + 12, y + 65, money(h.price), 16, hex(0xa5cbb9));
      bool unsafe = w.homeStructuralHold(Id(i));
      if (unsafe)
        ui.text(x + 12, y + 94, t("housing.structural_hold"), 12, hex(0xe0a484));
      if (h.tenant == none && !unsafe &&
          ui.button("rent" + std::to_string(i), {x + 12, y + 91, 90, 25}, t("action.rent")))
        act([&] { w.rentHome(w.player, Id(i)); });
      if (h.listed && ui.button("buyhome" + std::to_string(i), {x + width - 100, y + 91, 88, 25},
                                t("action.buy")))
        act([&] { w.buyHome(w.player, Id(i)); });
      if (h.tenant == w.player && !unsafe)
        ui.text(x + 12, y + 94, t("housing.yours"), 12, hex(0x8eb9a3));
      if (h.owner == w.residents[w.player].account && !h.listed &&
          ui.button("listHome" + std::to_string(i), {x + width - 116, y + 91, 104, 25},
                    t("housing.list")))
        act([&] { w.listHome(w.player, Id(i), h.price); });
      y += 137;
      if ((h.owner == w.residents[w.player].account || w.player == w.dormOwner) &&
          ui.button("removeHome" + std::to_string(i), {x, y, width, 32}, t("housing.remove")))
        act([&] {
          w.proposeHomeRemoval(w.player, Id(i), h.rent * 7 + 30000);
          tab = 4;
          scrollOffset = 0;
        });
      y += 40;
      if (h.tenant == w.player && h.arrears > 0) {
        ui.text(x, y, t("housing.arrears") + " " + money(h.arrears), 14, hex(0xd9a176));
        y += 30;
      }
    }
    return y;
  }
  static const char *structuralTitle(const StructuralWork &job) {
    if (job.replacesWall != none)
      return "structure.edit_door";
    switch (job.kind) {
    case StructuralKind::Partition: return "structure.partition";
    case StructuralKind::RemovePartition: return "structure.remove_wall";
    case StructuralKind::RemoveFloor: return "structure.remove_floor";
    case StructuralKind::RestoreFloor: return "structure.restore_floor";
    case StructuralKind::Transport: return "traffic.build";
    case StructuralKind::RemoveTransport: return "traffic.remove";
    case StructuralKind::CutSlab: return "structure.cut_slab";
    case StructuralKind::FillSlab: return "structure.fill_slab";
    case StructuralKind::RepairStructure:
      return job.wall == none ? "structure.rebuild_section" : "structure.repair_partition";
    }
    return "structure.title";
  }
  void openStructuralPlan(Id id) {
    inspectedStructure = id;
    structuralTopUp = "0";
    structureImpactPage = 0;
    showStructureImpact = true;
    structureImpactFilter = ImpactFilter::All;
    scrollOffset = 0;
  }
  static bool activeStructuralPlan(const StructuralWork &work) {
    return work.state != StructuralState::Completed && work.state != StructuralState::Cancelled;
  }
  bool reviewingStructure() const {
    return drawerOpen && tab == 4 && structuralOpen && inspectedStructure != none &&
           std::size_t(inspectedStructure) < world->structuralWorks.size() &&
           activeStructuralPlan(world->structuralWorks[inspectedStructure]);
  }
  static bool isWholeFloorWork(const StructuralWork &job) {
    return job.kind == StructuralKind::RemoveFloor || job.kind == StructuralKind::RestoreFloor;
  }
  void showStructuralSite(const StructuralWork &job) {
    setFirstPerson(false);
    currentFloor = job.floor;
    observerHeight = 0;
    cutaway = true;
    nextInstances = 0;
    if (isWholeFloorWork(job)) {
      cameraFocus = {};
      const auto &floor = world->floorPlans[job.floor];
      distance = float(std::max(floor.width, floor.depth));
      pitch = .95f;
    } else {
      cameraFocus = job.site;
      distance = 34;
      pitch = .5f;
    }
  }
  static ImpactFilter impactCategory(ClearanceKind kind) {
    switch (kind) {
    case ClearanceKind::Resident:
    case ClearanceKind::Belonging:
    case ClearanceKind::Remains:
    case ClearanceKind::Vehicle:
      return ImpactFilter::Contents;
    case ClearanceKind::Walking:
    case ClearanceKind::Exit:
    case ClearanceKind::Ladder:
    case ClearanceKind::Lift:
    case ClearanceKind::LiftTrip:
    case ClearanceKind::Road:
      return ImpactFilter::Access;
    default:
      return ImpactFilter::Property;
    }
  }
  std::string clearanceLabel(const ClearanceEntry &entry) {
    auto &w = *world;
    Id id = entry.id;
    auto name = [&](Id resident) { return w.displayName(resident, locale.language); };
    auto number = [&] { return " #" + std::to_string(id + 1); };
    auto owner = [&](Id account) {
      if (account == none)
        return std::string{};
      return " · " + t("structure.owner") + ": " +
             (account == w.dormAccount ? t("manage.treasury") : shareholderName(account));
    };
    switch (entry.kind) {
    case ClearanceKind::Bed: {
      const auto &home = w.housing[id];
      std::string tenant = home.tenant == none ? t("structure.vacant") : name(home.tenant);
      return t("housing.bed") + number() + owner(home.owner) + " · " +
             t("structure.tenant") + ": " + tenant;
    }
    case ClearanceKind::Facility: {
      const auto &f = w.facilities[id];
      return t(facilityKey(f.kind)) + number() + owner(f.owner);
    }
    case ClearanceKind::Wall:
      return t("structure.wall") + number() + owner(w.interiorWalls[id].owner);
    case ClearanceKind::Resident:
      return t("structure.occupant") + " · " + name(id);
    case ClearanceKind::Belonging: {
      const auto &item = w.items[id];
      return t(itemLabel(item.kind)) + number() + owner(item.owner);
    }
    case ClearanceKind::Remains:
      return t("structure.remains") + " · " + name(id);
    case ClearanceKind::Vehicle:
      return t(vehicleKey(w.vehicles[id].kind)) + number() + owner(w.vehicles[id].owner);
    case ClearanceKind::Walking:
      return t("structure.walking_route") + " · " + name(id);
    case ClearanceKind::Exit:
      return t("structure.entrance_access");
    case ClearanceKind::Ladder:
      return t("structure.ladder_access") + number();
    case ClearanceKind::Lift:
      return t("structure.lift_access") + number() + owner(w.facilities[w.lifts[id].facility].owner);
    case ClearanceKind::Road: {
      const auto &road = w.roads[id];
      return t(road.kind == RoadKind::Ramp ? "facility.ramp" : "facility.freight_lift") + number() +
             owner(w.facilities[road.facility].owner);
    }
    case ClearanceKind::LiftTrip:
      return t("structure.lift_trip") + " · " + name(id);
    case ClearanceKind::Workspace: {
      const auto &lease = w.workspaceLeases[id];
      return t("structure.workspace_lease") + number() + " · " + t("structure.tenant") + ": " +
             w.companies[lease.company].name;
    }
    case ClearanceKind::Locker: {
      const auto &lease = w.storageLeases[id];
      return t("structure.locker_lease") + number() + " · " + name(lease.holder) + " · " +
             t("structure.stored_items") + ": " + std::to_string(lease.items.size());
    }
    case ClearanceKind::HousingWork:
      return t("crew.housing") + number() + owner(w.housingWorks[id].payer);
    case ClearanceKind::FacilityWork:
      return t("crew.facility") + number() + owner(w.facilities[w.projects[id].facility].owner);
    case ClearanceKind::Expansion:
      return t("crew.expansion") + number() + owner(w.expansions[id].owner);
    case ClearanceKind::StructuralWork:
      return t(structuralTitle(w.structuralWorks[id])) + number() + owner(w.structuralWorks[id].payer);
    }
    return {};
  }
  float structuralImpactPanel(float x, float y, float width, Id id) {
    auto &w = *world;
    auto entries = w.inspectStructuralWork(id);
    auto holds = std::count_if(entries.begin(), entries.end(),
                               [](const auto &entry) { return entry.requiresClearance; });
    y = ui.wrap(x, y, width,
                t("structure.impact") + " · " + t("structure.outstanding") + ": " +
                    std::to_string(holds),
                15, hex(holds ? 0xe0bc76 : 0xa5cbb9)) + 8;
    y = ui.wrap(x, y, width, t("structure.impact_help"), 12, hex(0x9fb4b7)) + 8;
    constexpr std::array filterKeys{"structure.filter_all", "structure.filter_property",
                                    "structure.filter_contents", "structure.filter_access"};
    float buttonWidth = (width - 18) / filterKeys.size();
    for (std::size_t i = 0; i < filterKeys.size(); ++i) {
      auto filter = ImpactFilter(i);
      if (ui.button(filterKeys[i], {x + (buttonWidth + 6) * i, y, buttonWidth, 27},
                    t(filterKeys[i]), structureImpactFilter == filter)) {
        structureImpactFilter = filter;
        structureImpactPage = 0;
      }
    }
    y += 34;
    if (structureImpactFilter != ImpactFilter::All)
      std::erase_if(entries, [&](const auto &entry) {
        return impactCategory(entry.kind) != structureImpactFilter;
      });
    if (entries.empty())
      return ui.wrap(x, y, width, t("structure.no_entries"), 13, hex(0x9fb4b7)) + 8;
    std::stable_partition(entries.begin(), entries.end(),
                          [](const auto &entry) { return entry.requiresClearance; });
    constexpr int pageSize = 5;
    if (entries.size() > pageSize)
      y = historyPages("structureImpact", structureImpactPage, entries.size(), pageSize, x, y,
                       width);
    else
      structureImpactPage = 0;
    auto start = std::size_t(structureImpactPage * pageSize);
    for (std::size_t row = start; row < std::min(start + pageSize, entries.size()); ++row) {
      const auto &entry = entries[row];
      y = ui.wrap(x, y, width, (entry.requiresClearance ? t("structure.clear_first") + " · " : "") +
                                 clearanceLabel(entry),
                  13, hex(entry.requiresClearance ? 0xe0bc76 : 0xc2d1ce)) + 2;
      y = ui.wrap(x, y, width,
                  t("status.floor") + " " + std::to_string(int(std::round(entry.where.y / 3)) + 1) +
                      " · X/Z " + plotNumber(entry.where.x) + " / " + plotNumber(entry.where.z),
                  11, hex(0x9fb4b7)) + 9;
    }
    return y;
  }
  float structuralJobPanel(float x, float y, float width, const StructuralWork &job) {
    auto &w = *world;
    std::string id = std::to_string(job.id);
    y = ui.wrap(x, y, width, t(structuralTitle(job)) + " #" + std::to_string(job.id + 1), 16,
                hex(0xe0bc76)) + 6;
    y = ui.wrap(x, y, width, t("status.floor") + " " + std::to_string(job.floor + 1) + " · " +
                               money(job.budget) + " · " +
                               std::to_string(int(100 * (1 - job.remaining / job.total))) + "%",
                13, hex(0xa5cbb9)) + 8;
    bool slabRecovery = job.kind == StructuralKind::RepairStructure && job.wall == none;
    if (job.kind == StructuralKind::CutSlab || job.kind == StructuralKind::FillSlab || slabRecovery) {
      const auto &cut = job.opening;
      y = ui.wrap(x, y, width,
                  "X/Z " + plotNumber(cut.x0) + " / " + plotNumber(cut.z0) + " · " +
                      plotNumber(cut.x1 - cut.x0) + " × " + plotNumber(cut.z1 - cut.z0) + " m",
                  13, hex(0x9fb4b7)) + 8;
    } else if (isWholeFloorWork(job)) {
      const auto &plan = w.floorPlans[job.floor];
      y = ui.wrap(x, y, width, std::to_string(plan.width) + " × " + std::to_string(plan.depth) +
                                 " m",
                  13, hex(0x9fb4b7)) + 8;
    }
    if (!job.blocked.empty())
      y = ui.wrap(x, y, width, t(job.blocked), 13, hex(0xd9a081)) + 8;
    if (slabRecovery)
      y = ui.wrap(x, y, width, t(job.shored() ? "structure.shored" : "structure.shoring_pending"),
                  13, hex(0xd9a081)) + 6;
    float half = (width - 8) / 2;
    if (ui.button("locateStructure" + id, {x, y, half, 30}, t("structure.locate")))
      showStructuralSite(job);
    if (ui.button("structureDetails" + id, {x + half + 8, y, half, 30},
                  t(showStructureImpact ? "structure.contract" : "structure.impact")))
      showStructureImpact = !showStructureImpact;
    y += 36;
    if (showStructureImpact)
      return structuralImpactPanel(x, y, width, job.id);
    if (job.state == StructuralState::Proposed && job.actor == w.player) {
      y = constructionQuoteSummary(x, y, width, w.structuralWorkQuote(job.id));
      if (job.kind == StructuralKind::RemoveFloor) {
        if (ui.button("prepareClearance" + id, {x, y, width, 32}, t("structure.prepare_clearance")))
          act([&] { w.planFloorClearance(w.player, job.id); });
        y += 38;
      }
      if (ui.button("fundStructure" + id, {x, y, width, 32},
                    t("build.fund_quote") + " · " + money(job.budget)))
        act([&] { w.fundStructuralWork(w.player, job.id); });
      y += 38;
    }
    if (job.state != StructuralState::Proposed && job.team == none && selectedTeam != none) {
      if (ui.button("assignStructure" + id, {x, y, width, 32}, t("structure.hire")))
        act([&] { w.assignStructuralTeam(w.player, job.id, selectedTeam); });
      y += 38;
    }
    bool lostMaterials = job.material != none && !w.usableConstructionMaterials(job.material);
    if (job.actor == w.player && job.escrow != none &&
        (lostMaterials || job.blocked == "structure.error.funds")) {
      y = ui.wrap(x, y, width, t("structure.top_up_amount"), 13, hex(0x9fb4b7)) + 6;
      ui.input("structuralTopUp", {x, y, width, 32}, structuralTopUp, true);
      y += 38;
      if (lostMaterials) {
        if (ui.button("replaceStructuralMaterials" + id, {x, y, width, 32},
                      t("structure.replace_materials")))
          act([&] {
            w.replaceStructuralMaterials(w.player, job.id, std::stoll(structuralTopUp));
            structuralTopUp = "0";
          });
      } else if (ui.button("topUpStructure" + id, {x, y, width, 32}, t("structure.top_up")))
        act([&] {
          w.topUpStructuralWork(w.player, job.id, std::stoll(structuralTopUp));
          structuralTopUp = "0";
        });
      y += 38;
    }
    if (job.team != none && w.constructionTeams[job.team].members.contains(w.player)) {
      if (job.shored() && w.structuralDebris(job.id) != none) {
        if (ui.button("walkDebris" + id, {x, y, width, 32}, t("structure.walk_debris")))
          act([&] {
            w.travel(w.player, w.structuralDebrisDestination(w.player, job.id), TaskKind::None, none);
            paused = false;
          });
        y += 38;
        if (ui.button("haulDebris" + id, {x, y, width, 32}, t("structure.haul_debris")))
          act([&] { w.clearStructuralDebris(w.player, job.id); });
        y += 38;
      }
      y = ui.wrap(x, y, width, t(job.supplied ? "build.materials_ready" : "build.materials_wait"),
                  13, hex(0x9fb4b7)) + 8;
      bool needTools = (job.supplied || job.hauler != w.player) &&
                       w.constructionTool(w.player) == none;
      if (ui.button("walkStructure" + id, {x, y, width, 32},
                    t(needTools ? "structure.collect_tools" : "action.walk")))
        act([&] {
          w.travel(w.player, w.structuralDestination(w.player, job.id), TaskKind::None, none);
          paused = false;
        });
      y += 38;
      if (ui.button("startStructure" + id, {x, y, width, 32}, t("build.start")))
        act([&] {
          w.beginStructuralWork(w.player, job.id);
          paused = false;
        });
      y += 38;
    }
    if (job.actor == w.player) {
      if (ui.button("cancelStructure" + id, {x, y, width, 32}, t("structure.cancel")))
        act([&] { w.cancelStructuralWork(w.player, job.id); });
      y += 38;
    }
    return y;
  }
  float structuralPlannerPanel(float x, float y, float width) {
    auto &w = *world;
    if (reviewingStructure()) {
      if (ui.button("backToPlans", {x, y, width, 32}, t("structure.back_to_plans"))) {
        inspectedStructure = none;
        scrollOffset = 0;
      } else
        return structuralJobPanel(x, y + 40, width, w.structuralWorks[inspectedStructure]) + 16;
    }
    const auto &floor = w.floorPlans[currentFloor];
    y = ui.wrap(x, y, width, t("structure.integrity_title"), 15, hex(0xa5cbb9)) + 7;
    auto inspect = [&](std::string key, std::string title, Vec3 at, float integrity) {
      std::string text = title + " · " + t(integrityLabel(integrity)) + " · " +
                         std::to_string(int(std::lround(integrity * 100))) + "%";
      y = ui.wrap(x, y, width, text, 13, integrityColor(integrity)) + 5;
      if (ui.button(key, {x, y, width, 29},
                    t("structure.integrity_locate") + " · " + plotNumber(at.x) + " / " +
                        plotNumber(at.z))) {
        setFirstPerson(false);
        currentFloor = int(std::round(at.y / 3));
        cameraFocus = at;
        observerHeight = 0;
        distance = 14;
        pitch = .62f;
      }
      y += 36;
    };
    for (const auto &[section, integrity] : floor.slabIntegrity) {
      auto slab = slabSection(section.first, section.second);
      std::string key = std::to_string(section.first) + ":" + std::to_string(section.second);
      inspect("inspectSlab" + key,
              t("structure.integrity_slab"),
              {(slab.x0 + slab.x1) / 2, currentFloor * 3.f, (slab.z0 + slab.z1) / 2}, integrity);
      if (w.player == w.dormOwner || w.config.mode == Mode::Cheat) {
        if (ui.button("recoverSlab" + key, {x, y, width, 29}, t("structure.rebuild_section")))
          act([&] { openStructuralPlan(w.proposeStructureRecovery(w.player, currentFloor, slab)); });
        y += 36;
      }
    }
    bool wallDamage = false;
    for (const auto &wall : w.interiorWalls)
      if (wall.floor == currentFloor && wall.integrity < 1 && (wall.active || wall.integrity == 0)) {
        inspect("inspectWall" + std::to_string(wall.id),
                t("structure.partition") + " #" + std::to_string(wall.id + 1),
                (wall.a + wall.b) * .5f, wall.integrity);
        wallDamage = true;
        if (w.player == w.dormOwner || w.config.mode == Mode::Cheat) {
          if (ui.button("recoverWall" + std::to_string(wall.id), {x, y, width, 29},
                        t("structure.repair_partition")))
            act([&] { openStructuralPlan(w.proposeStructureRecovery(w.player, wall.floor, {}, wall.id)); });
          y += 36;
        }
      }
    if (floor.slabIntegrity.empty() && !wallDamage)
      y = ui.wrap(x, y, width, t("structure.integrity_clear"), 13, hex(0x9fb4b7)) + 10;
    std::vector<Id> visiblePlans;
    for (const auto &job : w.structuralWorks)
      if (activeStructuralPlan(job) &&
          (job.floor == currentFloor || job.actor == w.player ||
           (job.team != none && w.constructionTeams[job.team].members.contains(w.player))))
        visiblePlans.push_back(job.id);
    if (!visiblePlans.empty()) {
      y = ui.wrap(x, y, width, t("structure.plans"), 15, hex(0xa5cbb9)) + 7;
      constexpr int pageSize = 4;
      if (visiblePlans.size() > pageSize)
        y = historyPages("structurePlans", structurePlanPage, visiblePlans.size(), pageSize, x, y,
                         width);
      else
        structurePlanPage = 0;
      std::size_t start = structurePlanPage * pageSize;
      for (std::size_t i = start; i < std::min(start + pageSize, visiblePlans.size()); ++i) {
        const auto &job = w.structuralWorks[visiblePlans[i]];
        if (ui.button("inspectStructure" + std::to_string(job.id), {x, y, width, 32},
                      "#" + std::to_string(job.id + 1) + " · " + t(structuralTitle(job))))
          openStructuralPlan(job.id);
        y += 38;
      }
    }
    if (editingWall != none && (!w.interiorWalls[editingWall].active ||
                                w.interiorWalls[editingWall].floor != currentFloor))
      editingWall = none;
    y = ui.wrap(x, y, width, t("structure.help"), 13, hex(0x9fb4b7)) + 15;
    if (editingWall == none) {
      ui.text(x, y, t("structure.start"), 13, hex(0xb8c8c9));
      y += 24;
      ui.input("structureX", {x, y, width / 2 - 6, 32}, buildX, true);
      ui.input("structureZ", {x + width / 2 + 6, y, width / 2 - 6, 32}, buildZ, true);
      y += 42;
      float column = width / 2 - 6;
      float lengthBottom = ui.wrap(x, y, column, t("structure.length"), 12, hex(0xb8c8c9));
      float angleBottom =
          ui.wrap(x + column + 12, y, column, t("structure.angle"), 12, hex(0xb8c8c9));
      y = std::max(lengthBottom, angleBottom) + 6;
      ui.input("wallLength", {x, y, column, 32}, wallLength, true);
      ui.input("wallAngle", {x + column + 12, y, column, 32}, wallAngle, true);
      y += 42;
    } else {
      if (ui.button("cancelDoorEdit", {x, y, width, 30},
                    t("structure.editing_door") + " #" + std::to_string(editingWall + 1), true))
        editingWall = none;
      y += 38;
    }
    if (ui.button("wallDoor", {x, y, width, 32}, t(wallDoor ? "structure.door" : "structure.solid"),
                  wallDoor))
      wallDoor = !wallDoor;
    y += 42;
    if (wallDoor) {
      y = ui.wrap(x, y, width, t("structure.door_dimensions"), 13, hex(0x9fb4b7)) + 8;
      ui.input("doorWidth", {x, y, width / 2 - 6, 32}, doorWidth, true);
      ui.input("doorOffset", {x + width / 2 + 6, y, width / 2 - 6, 32}, doorOffset, true);
      y += 42;
    }
    if (ui.button("wallPropose", {x, y, width, 34},
                  t(editingWall == none ? "structure.partition" : "structure.edit_door")))
      act([&] {
        float passage = wallDoor ? std::stof(doorWidth) : 1.6f;
        float offset = wallDoor ? std::stof(doorOffset) : 0.f;
        if (editingWall == none) {
          Vec3 a{std::stof(buildX), currentFloor * 3.f, std::stof(buildZ)};
          float angle = std::stof(wallAngle) * .01745329252f;
          Vec3 b = a + Vec3{std::cos(angle), 0, std::sin(angle)} * std::stof(wallLength);
           openStructuralPlan(w.proposePartition(w.player, currentFloor, a, b, wallDoor, passage,
                                                 offset));
         } else {
           openStructuralPlan(w.proposeDoorwayEdit(w.player, editingWall, wallDoor, passage, offset));
          editingWall = none;
        }
      });
    y += 44;
    ui.text(x, y, t("traffic.build"), 16, hex(0xb9cfc4));
    y += 30;
    ui.text(x, y, t("traffic.end_floor"), 13, hex(0x9fb4b7));
    y += 24;
    ui.input("roadEndFloor", {x, y, width / 2 - 6, 32}, roadEndFloor, true);
    ui.input("roadLength", {x + width / 2 + 6, y, width / 2 - 6, 32}, roadLength, true);
    y += 42;
    for (auto kind : {RoadKind::Ramp, RoadKind::FreightLift}) {
      if (ui.button("roadBuild" + std::to_string(int(kind)), {x, y, width, 32},
                    t(kind == RoadKind::Ramp ? "facility.ramp" : "facility.freight_lift")))
        act([&] {
           openStructuralPlan(w.proposeRoad(w.player, kind, currentFloor,
                                            std::stoi(roadEndFloor) - 1,
                                            {std::stof(buildX), currentFloor * 3.f,
                                             std::stof(buildZ)}, std::stof(roadLength)));
        });
      y += 40;
    }
    for (const auto &road : w.roads)
      if (road.active && (road.from == currentFloor || road.to == currentFloor)) {
        if (ui.button("roadRemove" + std::to_string(road.id), {x, y, width, 32},
                      t("traffic.remove") + " #" + std::to_string(road.id + 1)))
           act([&] { openStructuralPlan(w.proposeRoadRemoval(w.player, road.id)); });
        y += 40;
      }
    if (currentFloor > 0) {
      if (ui.button("slabPlanning", {x, y, width, 34}, t("structure.partial_slab"), slabPlanning))
        slabPlanning = !slabPlanning;
      y += 44;
      if (slabPlanning && w.floorPlans[currentFloor].deck) {
        y = ui.wrap(x, y, width, t("structure.slab_help"), 13, hex(0x9fb4b7)) + 10;
        ui.input("slabX", {x, y, width / 2 - 6, 32}, buildX, true);
        ui.input("slabZ", {x + width / 2 + 6, y, width / 2 - 6, 32}, buildZ, true);
        y += 42;
        ui.input("slabWidth", {x, y, width / 2 - 6, 32}, slabWidth, true);
        ui.input("slabDepth", {x + width / 2 + 6, y, width / 2 - 6, 32}, slabDepth, true);
        y += 42;
        if (ui.button("slabCut", {x, y, width, 34}, t("structure.cut_slab")))
          act([&] {
            float minX = std::stof(buildX), minZ = std::stof(buildZ);
             openStructuralPlan(w.proposeSlabWork(w.player, currentFloor,
                                                  {minX, minX + std::stof(slabWidth), minZ,
                                                   minZ + std::stof(slabDepth)}, false));
          });
        y += 42;
        const auto &openings = w.floorPlans[currentFloor].openings;
        for (std::size_t i = 0; i < openings.size(); ++i) {
          auto cut = openings[i];
          std::string coordinates = plotNumber(cut.x0) + " / " + plotNumber(cut.z0);
          if (ui.button("slabFill" + std::to_string(i), {x, y, width, 32},
                        t("structure.fill_slab") + " · " + coordinates))
             act([&] { openStructuralPlan(w.proposeSlabWork(w.player, currentFloor, cut, true)); });
          y += 40;
        }
      }
      if (ui.button("floorChange", {x, y, width, 34},
                    t(w.floorPlans[currentFloor].deck ? "structure.remove_floor"
                                                      : "structure.restore_floor")))
        act([&] {
           openStructuralPlan(w.proposeFloorChange(w.player, currentFloor,
                                                   !w.floorPlans[currentFloor].deck));
        });
      y += 44;
      y = ui.wrap(x, y, width, t("structure.clearance_help"), 13, hex(0xa9b8bb)) + 12;
    }
    for (const auto &wall : w.interiorWalls)
      if (wall.active && wall.floor == currentFloor) {
        Id payer = w.player == w.dormOwner ? w.dormAccount : w.residents[w.player].account;
        if (wall.owner == payer) {
          if (ui.button("editDoor" + std::to_string(wall.id), {x, y, width, 32},
                        t("structure.edit_door") + " #" + std::to_string(wall.id + 1))) {
            editingWall = wall.id;
            wallDoor = wall.door;
            doorWidth = std::to_string(wall.doorWidth);
            doorOffset = std::to_string(wall.doorOffset);
            scrollOffset = 0;
          }
          y += 40;
        }
        if (ui.button("removeWall" + std::to_string(wall.id), {x, y, width, 32},
                      t("structure.remove_wall") + " #" + std::to_string(wall.id + 1)))
           act([&] { openStructuralPlan(w.proposePartitionRemoval(w.player, wall.id)); });
        y += 40;
      }
    return y;
  }
  float constructionTeamsPanel(float x, float y, float width) {
    auto &w = *world;
    if (ui.button("becomeForeman", {x, y, width, 34}, t("structure.become_foreman")))
      act([&] {
        if (w.builderCommitted(w.player))
          throw std::runtime_error("structure.error.busy");
        const auto &r = w.residents[w.player];
        Id shop = r.role == Role::Builder && r.jobSite != none
                      ? r.jobSite
                      : w.nearestAt(w.position(w.player), FacilityKind::Workshop);
        if (shop == none)
          throw std::runtime_error("structure.error.workshop");
        if (r.role != Role::Builder || r.jobSite != shop)
          w.chooseJob(w.player, Role::Builder, shop);
        selectedTeam = w.createConstructionTeam(w.player, shop, w.player);
      });
    y += 46;
    for (auto &team : w.constructionTeams) {
      if (team.members.empty())
        continue;
      if (ui.button("crew" + std::to_string(team.id), {x, y, width, 32},
                    t("structure.team") + " #" + std::to_string(team.id + 1) + " · " +
                        std::to_string(team.members.size()),
                    selectedTeam == team.id))
        selectedTeam = team.id;
      y += 40;
      if (selectedTeam != team.id)
        continue;
      y = ui.wrap(x, y, width,
                  t("structure.foreman") + " · " + w.displayName(team.foreman, locale.language), 14,
                  hex(0xb9cfc4)) +
          12;
      if (ui.button("recruitCrew", {x, y, width, 32}, t("structure.recruit")))
        act([&] {
          for (Id candidate : w.facilities[team.workshop].employees)
            if (candidate != team.foreman && w.residents[candidate].automatic &&
                team.members.size() < 8)
              try {
                w.recruitConstructionWorker(w.player, team.id, candidate);
              } catch (const std::runtime_error &) {
              }
        });
      y += 40;
      if (ui.button("joinCrew", {x, y, width, 32}, t("structure.join")))
        act([&] {
          if (w.builderCommitted(w.player))
            throw std::runtime_error("structure.error.busy");
          w.chooseJob(w.player, Role::Builder, team.workshop);
          w.recruitConstructionWorker(w.player, team.id, w.player);
        });
      y += 40;
      if (selected != team.foreman && team.members.contains(selected)) {
        if (ui.button("appointCrew", {x, y, width, 32}, t("structure.appoint")))
          act([&] { w.appointForeman(w.player, team.id, selected); });
        y += 40;
      }
      if (selected != w.player && team.members.contains(selected)) {
        if (ui.button("dismissCrew", {x, y, width, 32}, t("structure.dismiss")))
          act([&] { w.removeConstructionWorker(w.player, team.id, selected); });
        y += 40;
      }
      for (Id worker : team.members)
        y = ui.wrap(x, y, width, w.displayName(worker, locale.language), 13, hex(0xa1b7bb)) + 8;
      if (team.contract != none) {
        const auto &contract = w.crewContracts[team.contract];
        y = ui.wrap(x, y, width,
                    t("crew.assigned") + " · " +
                        t(contract.kind == CrewContractKind::Facility    ? "crew.facility"
                          : contract.kind == CrewContractKind::Housing   ? "crew.housing"
                          : contract.kind == CrewContractKind::Expansion ? "crew.expansion"
                                                                         : "crew.repair") +
                        " #" + std::to_string(contract.work + 1),
                    14, hex(0xe0bc76)) +
            12;
        y = ui.wrap(x, y, width, t("crew.help"), 13, hex(0x9fb4b7)) + 12;
        Id lead =
            contract.kind == CrewContractKind::Facility    ? w.projects[contract.work].worker
            : contract.kind == CrewContractKind::Housing   ? w.housingWorks[contract.work].worker
            : contract.kind == CrewContractKind::Expansion ? w.expansions[contract.work].worker
                                                           : w.repairs[contract.work].worker;
        if (lead == none && team.foreman == w.player && contract.kind != CrewContractKind::Repair) {
          if (ui.button("takeCrewLead", {x, y, width, 32}, t("build.work")))
            act([&] {
              w.takeCrewLead(w.player, contract.id);
              paused = false;
            });
          y += 40;
        } else if (lead == w.player) {
          y = leadConstructionPanel(x, y, width, contract.kind, contract.work);
        } else if (lead != none && team.members.contains(w.player)) {
          if (ui.button("walkCrewContract", {x, y, width, 32}, t("action.walk")))
            act([&] {
              w.travel(w.player, w.crewContractDestination(w.player, contract.id),
                       TaskKind::CrewWork, contract.id);
              paused = false;
            });
          y += 40;
          if (ui.button("startCrewContract", {x, y, width, 32}, t("build.start")))
            act([&] {
              w.beginCrewContractWork(w.player, contract.id);
              paused = false;
            });
          y += 40;
        }
        if (ui.button("releaseCrewContract", {x, y, width, 32}, t("crew.release")))
          act([&] { w.cancelCrewContract(w.player, contract.id); });
        y += 40;
      } else if (team.work == none) {
        auto offer = [&](CrewContractKind kind, Id id, Id shop) {
          if (shop != team.workshop)
            return;
          const char *key = kind == CrewContractKind::Facility    ? "crew.facility"
                            : kind == CrewContractKind::Housing   ? "crew.housing"
                            : kind == CrewContractKind::Expansion ? "crew.expansion"
                                                                  : "crew.repair";
          if (ui.button("crewOffer" + std::to_string(int(kind)) + "-" + std::to_string(id),
                        {x, y, width, 32},
                        t("structure.hire") + " · " + t(key) + " #" + std::to_string(id + 1)))
            act([&] { w.assignCrewContract(w.player, team.id, kind, id); });
          y += 40;
        };
        for (const auto &job : w.projects)
          if (job.state == ProjectState::Funded || job.state == ProjectState::Working)
            offer(CrewContractKind::Facility, job.id,
                  job.source != none
                      ? job.source
                      : w.nearestAt(w.facilities[job.facility].pos, FacilityKind::Workshop));
        for (const auto &job : w.housingWorks)
          if (!job.cancelled &&
              (job.state == ProjectState::Funded || job.state == ProjectState::Working))
            offer(CrewContractKind::Housing, job.id, job.workshop);
        for (const auto &job : w.expansions)
          if (!job.complete)
            offer(CrewContractKind::Expansion, job.id,
                  job.workshop != none ? job.workshop
                                       : w.nearestAt(job.site, FacilityKind::Workshop));
        for (const auto &job : w.repairs)
          if (!job.complete && job.worker != none)
            offer(CrewContractKind::Repair, job.id, job.workshop);
      }
      if (team.members.contains(w.player)) {
        if (ui.button("leaveCrew", {x, y, width, 32}, t("structure.leave")))
          act([&] { w.removeConstructionWorker(w.player, team.id, w.player); });
        y += 40;
      }
    }
    return y;
  }
  float structuresPanel(float x, float y, float width) {
    auto &w = *world;
    if (ui.button("structuralOpen", {x, y, width, 36}, t("structure.title"), structuralOpen))
      structuralOpen = !structuralOpen;
    y += 46;
    if (!structuralOpen)
      return y;
    y = structuralPlannerPanel(x, y, width);
    if (reviewingStructure())
      return y;
    y = constructionTeamsPanel(x, y, width);
    for (const auto &job : w.structuralWorks)
      if (job.state == StructuralState::Cancelled && job.material != none &&
          w.usableConstructionMaterials(job.material) && w.items[job.material].reservedAt == none &&
          (job.actor == w.player || w.residents[w.player].jobSite == job.workshop)) {
        y = ui.wrap(x, y, width, t("structure.salvage") + " #" + std::to_string(job.id + 1), 14,
                    hex(0xd4b975)) +
            12;
        const auto &item = w.items[job.material];
        Vec3 goal =
            item.carrier == w.player ? w.facilities[job.workshop].pos + Vec3{1.6f, 0, 0} : item.pos;
        if (ui.button("salvageWalk" + std::to_string(job.id), {x, y, width, 32}, t("action.walk")))
          act([&] {
            w.travel(w.player, goal, TaskKind::None, none);
            paused = false;
          });
        y += 40;
        if (ui.button("salvageAction" + std::to_string(job.id), {x, y, width, 32},
                      t(item.carrier == w.player ? "structure.return_materials"
                                                 : "structure.collect_materials")))
          act([&] {
            if (item.carrier == w.player)
              w.returnStructuralSalvage(w.player, job.id);
            else
              w.collectStructuralSalvage(w.player, job.id);
          });
        y += 40;
      }
    return y + 12;
  }
  static Money constructionOfferAmount(const std::string &input) {
    std::size_t end = 0;
    Money amount = std::stoll(input, &end);
    if (end != input.size())
      throw std::runtime_error("structure.error.offer");
    return amount;
  }
  float constructionQuoteSummary(float x, float y, float width, const ConstructionQuote &quote) {
    auto &w = *world;
    auto payer = quote.payer == w.dormAccount ? t("manage.treasury") : shareholderName(quote.payer);
    y = ui.wrap(x, y, width, t("build.payer") + ": " + payer, 13, hex(0xa5cbb9)) + 8;
    y = ui.wrap(x, y, width,
                t("build.contract_amount") + ": " + money(quote.budget) + " · " +
                    t("build.plot_permit") + ": " + money(quote.permit),
                14, hex(0xc5d2ce)) + 8;
    if (quote.workshop == none)
      return y;
    return ui.wrap(x, y, width,
                   t("facility.workshop") + " #" + std::to_string(quote.workshop + 1) + " · " +
                       t("build.material_units") + ": " + std::to_string(quote.materials),
                   13, hex(0x9fb4b7)) + 10;
  }
  float constructionRecoveryPanel(float x, float y, float width, CrewContractKind kind, Id work) {
    auto &w = *world;
    auto recovery = w.constructionRecovery(kind, work);
    if (!recovery)
      return y;
    y = ui.wrap(x, y, width, t("structure.error.replacement_materials"), 13,
                hex(0xd9a081)) + 8;
    if (!w.controlsConstructionFunds(w.player, recovery->payer))
      return y;
    Money topUp = std::max(Money(0), recovery->replacementCost -
                                         w.accounts[recovery->escrow].balance);
    std::string label = t("structure.replace_materials");
    if (topUp > 0)
      label += " · " + money(topUp);
    if (ui.button("replaceConstruction" + std::to_string(int(kind)) + "-" + std::to_string(work),
                  {x, y, width, 32}, label))
      act([&] { w.replaceConstructionMaterials(w.player, kind, work, topUp); });
    return y + 40;
  }
  float constructionSettlementPanel(float x, float y, float width, CrewContractKind kind,
                                    Id work) {
    auto &w = *world;
    auto order = w.constructionSettlement(kind, work);
    if (!order)
      return y;
    std::string key = std::to_string(int(kind)) + "-" + std::to_string(work);
    bool payer = w.controlsConstructionFunds(w.player, order->payer);
    if (!order->cancelled) {
      if (!payer)
        return y;
      Money refund = order->escrow == none ? 0 : w.accounts[order->escrow].balance;
      if (ui.button("cancelPaidWork" + key, {x, y, width, 32},
                    t("structure.cancel") + " · " + money(refund)))
        act([&] { w.cancelConstruction(w.player, kind, work); });
      y += 38;
      if (kind == CrewContractKind::Facility &&
          w.projects[work].state != ProjectState::Funded &&
          w.projects[work].state != ProjectState::Working)
        return y;
      std::pair selection{kind, work};
      if (constructionTopUp != selection) {
        if (ui.button("openTopUp" + key, {x, y, width, 32}, t("structure.top_up"))) {
          constructionTopUp = selection;
          constructionTopUpAmount = "0";
        }
        return y + 38;
      }
      y = ui.wrap(x, y, width, t("structure.top_up_amount"), 13, hex(0x9fb4b7)) + 6;
      ui.input("paidWorkTopUp" + key, {x, y, width, 32}, constructionTopUpAmount, true);
      y += 38;
      if (ui.button("fundTopUp" + key, {x, y, width, 32}, t("structure.top_up")))
        act([&] {
          std::size_t end = 0;
          auto amount = std::stoll(constructionTopUpAmount, &end);
          if (end != constructionTopUpAmount.size())
            throw std::runtime_error("structure.error.offer");
          w.topUpConstruction(w.player, kind, work, amount);
          constructionTopUp.reset();
        });
      return y + 38;
    }
    const auto &worker = w.residents[w.player];
    if (!w.usableConstructionMaterials(order->material) || order->workshop == none ||
        (!payer && worker.jobSite != order->workshop))
      return y;
    y = ui.wrap(x, y, width, t("structure.salvage"), 13, hex(0xd9b679)) + 8;
    const auto &item = w.items[order->material];
    bool returning = item.carrier == w.player;
    if (ui.button("walkPaidSalvage" + key, {x, y, width, 32}, t("action.walk")))
      act([&] {
        Vec3 destination = returning ? w.facilities[order->workshop].pos + Vec3{1.6f, 0, 0}
                                     : item.pos;
        w.travel(w.player, destination, TaskKind::None, none);
        paused = false;
      });
    y += 38;
    auto action = returning ? t("structure.return_shipment") + " · " + money(order->buyback)
                            : t("structure.collect_materials");
    if (ui.button("settlePaidSalvage" + key, {x, y, width, 32}, action))
      act([&] {
        if (returning)
          w.returnConstructionSalvage(w.player, kind, work);
        else
          w.collectConstructionSalvage(w.player, kind, work);
      });
    return y + 40;
  }
  float facilityConstructionPanel(float x, float y, float width) {
    auto &w = *world;
    ui.text(x, y, t("build.new_facility"), 18, hex(0xa5cbb9));
    y += 32;
    if (facilityDraft && facilityDraft->actor != w.player)
      facilityDraft.reset();
    if (facilityDraft) {
      const auto &draft = *facilityDraft;
      const auto &quote = draft.quote;
      y = ui.wrap(x, y, width,
                  t(facilityKey(draft.kind)) + " · " + t("status.floor") + " " +
                      std::to_string(draft.floor + 1) + " · X/Z " +
                      plotNumber(draft.site.x) + " / " + plotNumber(draft.site.z) + " · " +
                      std::to_string(draft.stations) + " " + t("build.station_count"),
                  14, hex(0xc5d2ce)) + 8;
      y = constructionQuoteSummary(x, y, width, quote);
      if (ui.button("buildCommission", {x, y, width, 36},
                    t("build.fund_quote") + " · " + money(quote.budget + quote.permit), true))
        act([&] {
          w.commissionFacility(draft.actor, draft.kind, draft.floor, draft.site, draft.stations,
                               draft.company, &quote);
          facilityDraft.reset();
          notify(t("build.facility_commissioned"));
        });
      y += 44;
      if (ui.button("editFacilitySurvey", {x, y, width, 32}, t("build.edit_survey")))
        facilityDraft.reset();
      return y + 42;
    }
    if (ui.button("buildKindPrev", {x, y, 32, 34}, "←"))
      buildKind = buildKind == int(FacilityKind::Locker) ? int(FacilityKind::Washbasin)
                  : buildKind == 0                       ? int(FacilityKind::Locker)
                                                         : buildKind - 1;
    ui.text(x + 42, y + 9, t(facilityKey(FacilityKind(buildKind))), 13, hex(0xd3dfda));
    if (ui.button("buildKindNext", {x + width - 32, y, 32, 34}, "→"))
      buildKind = buildKind == int(FacilityKind::Washbasin) ? int(FacilityKind::Locker)
                  : buildKind == int(FacilityKind::Locker)  ? 0
                                                            : buildKind + 1;
    y += 48;
    ui.text(x, y, "X / Z (m)", 13, hex(0x9fb4b7));
    y += 22;
    ui.input("buildX", {x, y, width / 2 - 6, 34}, buildX, true);
    ui.input("buildZ", {x + width / 2 + 6, y, width / 2 - 6, 34}, buildZ, true);
    y += 46;
    ui.text(x, y, t("build.stations"), 13, hex(0x9fb4b7));
    y += 24;
    ui.input("buildStations", {x, y, 70, 34}, buildStations, true);
    y += 46;
    bool companyEligible = buildKind == int(FacilityKind::Office) &&
                           w.directsCompany(w.player, selectedCompany, true);
    if (companyEligible) {
      if (ui.button("companyConstruction", {x, y, width, 32},
                    t("company.fund_build") + " · " + w.companies[selectedCompany].name,
                    companyConstruction))
        companyConstruction = !companyConstruction;
      y += 42;
    }
    if (ui.button("surveyFacility", {x, y, width, 36}, t("build.survey")))
      act([&] {
        Id company = companyConstruction && companyEligible ? selectedCompany : none;
        auto kind = FacilityKind(buildKind);
        Vec3 site;
        int stations;
        try {
          site = {std::stof(buildX), currentFloor * 3.f, std::stof(buildZ)};
          std::size_t end = 0;
          stations = std::stoi(buildStations, &end);
          if (end != buildStations.size())
            throw std::invalid_argument("station count");
        } catch (const std::logic_error &) {
          throw std::runtime_error("build.error.survey");
        }
        auto quote = w.surveyFacility(w.player, kind, currentFloor, site, stations, company);
        facilityDraft = FacilityDraft{w.player, company, kind, currentFloor, stations, site, quote};
      });
    return y + 46;
  }
  float housingConstructionPanel(float x, float y, float width) {
    auto &w = *world;
    if (housingDraft && housingDraft->actor != w.player)
      housingDraft.reset();
    if (housingDraft) {
      const auto &draft = *housingDraft;
      const auto &quote = draft.quote;
      bool bed = draft.kind == HousingWorkKind::BuildBed;
      std::string details = bed ? "X/Z " + plotNumber(quote.site.x) + " / " + plotNumber(quote.site.z)
                                : std::to_string(quote.width) + " × " +
                                      std::to_string(quote.depth) + " m";
      y = ui.wrap(x, y, width,
                  t(bed ? "housing.bed" : "build.survey_floor") + " · " + t("status.floor") + " " +
                      std::to_string(draft.floor + (bed ? 1 : 2)) + " · " + details,
                  14, hex(0xc5d2ce)) + 8;
      y = constructionQuoteSummary(x, y, width, quote);
      if (ui.button("fundHousingSurvey", {x, y, width, 36},
                    t("build.fund_quote") + " · " + money(quote.budget), true))
        act([&] {
          if (bed)
            w.commissionBed(draft.actor, draft.floor, quote.site, &quote);
          else
            w.commissionFloor(draft.actor, quote.width, quote.depth, &quote);
          housingDraft.reset();
        });
      y += 44;
      if (ui.button("closeHousingSurvey", {x, y, width, 32}, t("action.close")))
        housingDraft.reset();
      return y + 42;
    }
    if (ui.button("buildBed", {x, y, width, 34}, t("build.survey_bed")))
      act([&] {
        Vec3 site{std::stof(buildX), currentFloor * 3.f, std::stof(buildZ)};
        auto quote = w.surveyBed(w.player, currentFloor, site);
        housingDraft = HousingDraft{w.player, HousingWorkKind::BuildBed, currentFloor, quote};
        scrollOffset = 0;
      });
    y += 44;
    if (w.player == w.dormOwner || w.config.mode == Mode::Cheat) {
      auto l = w.layout(currentFloor);
      if (ui.button("buildFloor", {x, y, width, 34}, t("build.survey_floor")))
        act([&] {
          auto quote = w.surveyNewFloor(w.player, int(l.width), int(l.depth));
          housingDraft = HousingDraft{w.player, HousingWorkKind::AddFloor, w.config.floors - 1,
                                      quote};
          scrollOffset = 0;
        });
      y += 42;
    }
    return y;
  }
  float housingRelocationAddress(float x, float y, float width, Id bed) {
    return ui.wrap(x, y, width,
                   t("housing.replacement_address") + " · #" + std::to_string(bed + 1) + " · " +
                       t("status.floor") + " " + std::to_string(world->housing[bed].floor + 1),
                   13, hex(0xb9cfc4)) + 8;
  }
  float homeEvictionPanel(float x, float y, float width, const HousingWork &job, bool current) {
    auto &w = *world;
    Id tenant = w.housing[job.home].tenant;
    bool planner = w.player == job.actor;
    auto key = std::to_string(job.id);
    const auto *incident = job.evictionIncident == none ? nullptr : &w.incidents[job.evictionIncident];
    if (incident && (planner || incident->victim == w.player)) {
      y = ui.wrap(x, y, width,
                  t("security.eviction") + " #" + std::to_string(incident->id + 1) + " · " +
                      t(incident->resolved ? "security.closed"
                        : incident->reported ? "security.reported_state" : "security.unreported"),
                  13, hex(0xd9a081)) + 8;
      for (const auto &harm : job.evictionHarm)
        if (harm.actor == w.player || harm.victim == w.player)
          y = ui.wrap(x, y, width,
                      t(harm.fatal ? "housing.eviction_death" : "housing.eviction_injury") + " · " +
                          w.displayName(harm.victim, locale.language) + " · " +
                          w.displayName(harm.actor, locale.language),
                      13, hex(0xd9a081)) + 8;
    }
    if (!current || job.state != ProjectState::AwaitingConsent || tenant == none ||
        !job.refused.contains(tenant))
      return y;
    bool active = incident && !incident->resolved &&
                  incident->offender == job.actor && incident->victim == tenant;
    if (planner) {
      y = ui.wrap(x, y, width, t("housing.force_warning"), 13, hex(0xd9a081)) + 8;
      if (ui.button("walkEviction" + key, {x, y, width, 32}, t("action.walk")))
        act([&] {
          w.travel(w.player, w.accessible(job.site + Vec3{1.5f, 0, 0}), TaskKind::None, none);
          paused = false;
        });
      y += 38;
      if (w.homeEvictionReady(job.id)) {
        if (ui.button("forceRemoval" + key, {x, y, width, 32}, t("housing.force")))
          act([&] { w.fundHomeRemoval(w.player, job.id, true); });
        y += 38;
      } else {
        if (active)
          y = ui.wrap(x, y, width, t("housing.eviction_pending"), 13, hex(0xd9a081)) + 8;
        if (ui.button("beginEviction" + key, {x, y, width, 32}, t("housing.eviction_demand")))
          act([&] { w.beginHomeEviction(w.player, job.id); });
        y += 38;
      }
    }
    if (active && w.player == tenant) {
      if (job.evictionYieldUntil <= w.time) {
        if (ui.button("yieldEviction" + key, {x, y, width, 32}, t("housing.eviction_yield")))
          act([&] { w.yieldHomeEviction(w.player, job.id); });
        y += 38;
      }
      if (!incident->reported) {
        if (ui.button("reportEviction" + key, {x, y, width, 32}, t("security.file")))
          act([&] { w.fileCrimeReport(w.player, incident->id); });
        y += 38;
      }
    }
    return y;
  }
  float managementPanel(float x, float y, float width) {
    auto &w = *world;
    if (reviewingStructure())
      return structuresPanel(x, y, width);
    if (housingDraft && housingDraft->actor == w.player)
      return housingConstructionPanel(x, y, width);
    if (repairDraft && repairDraft->actor != w.player)
      repairDraft.reset();
    if (repairDraft) {
      const auto &draft = *repairDraft;
      const auto &facility = w.facilities[draft.facility];
      y = ui.wrap(x, y, width,
                  t("repair.survey") + " · " + t(facilityKey(facility.kind)) + " #" +
                      std::to_string(facility.id + 1) + " · " + t("status.floor") + " " +
                      std::to_string(facility.floor + 1),
                  16, hex(0xc5d2ce)) + 12;
      y = constructionQuoteSummary(x, y, width, draft.quote);
      if (ui.button("fundRepairQuote", {x, y, width, 36},
                    t("build.fund_quote") + " · " + money(draft.quote.budget), true))
        act([&] {
          w.requestRepair(draft.actor, draft.facility, &draft.quote);
          repairDraft.reset();
        });
      y += 44;
      if (ui.button("closeRepairQuote", {x, y, width, 32}, t("action.close")))
        repairDraft.reset();
      return y + 42;
    }
    ui.text(x, y, t("manage.title"), 22, hex(0xe4e8e0));
    y += 45;
    if (w.config.layoutVersion > 1) {
      y = structuresPanel(x, y, width);
      y = facilityConstructionPanel(x, y, width);
      y = housingConstructionPanel(x, y, width);
    }
    for (auto &job : w.housingWorks)
      if ((job.state != ProjectState::Completed ||
           (job.evictionIncident != none &&
            (job.actor == w.player || w.incidents[job.evictionIncident].victim == w.player)) ||
           (job.offeredTenant == w.player && w.homeRelocationPending(job.id)) ||
           (job.cancelled && w.usableConstructionMaterials(job.material))) &&
          (job.floor == currentFloor || job.actor == w.player || job.worker == w.player ||
           (job.evictionIncident != none && w.incidents[job.evictionIncident].victim == w.player) ||
           (job.offeredTenant == w.player && w.homeRelocationPending(job.id)) ||
           (job.kind == HousingWorkKind::RemoveBed && job.state == ProjectState::AwaitingConsent &&
            (w.housing[job.home].tenant == w.player ||
             w.housing[job.home].owner == w.residents[w.player].account)) ||
           (job.cancelled && w.residents[w.player].jobSite == job.workshop))) {
        y = ui.wrap(x, y, width,
                    t(job.kind == HousingWorkKind::AddFloor    ? "housing.add_floor"
                      : job.kind == HousingWorkKind::RemoveBed ? "housing.remove"
                                                               : "housing.build_bed") +
                        " #" + std::to_string(job.id + 1),
                    15, hex(0xe0bc76)) +
            10;
        y = constructionRecoveryPanel(x, y, width, CrewContractKind::Housing, job.id);
        y = constructionSettlementPanel(x, y, width, CrewContractKind::Housing, job.id);
        if (job.state == ProjectState::AwaitingConsent) {
          y = ui.wrap(x, y, width, t("housing.relocation_offer") + " " + money(job.offer), 13,
                      hex(0xaabec0)) +
              10;
          const auto &home = w.housing[job.home];
          bool current = w.homeRemovalNoticeCurrent(job.id);
          bool ownsHome = home.owner == w.residents[w.player].account;
          bool rentsHome = home.tenant == w.player;
          y = ui.wrap(x, y, width,
                      t("structure.buyout") + " · " +
                          money(job.ownerOffer < 0 ? home.price : job.ownerOffer),
                      13, hex(0xaabec0)) + 8;
          if (!current)
            y = ui.wrap(x, y, width, t("build.notice_changed"), 13, hex(0xd9a081)) + 8;
          if (job.replacement != none) {
            y = housingRelocationAddress(x, y, width, job.replacement);
            if (job.replacementRent >= 0)
              y = ui.wrap(x, y, width, money(job.replacementRent) + t("storage.per_day"), 13,
                          hex(0xb9cfc4)) + 8;
          }
          if (current && (rentsHome || ownsHome) && !job.consented.contains(w.player)) {
            if (ui.button("agreeRelocation" + std::to_string(job.id), {x, y, width, 32},
                          t("build.consent_yes")))
              act([&] { w.consentHomeRemoval(w.player, job.id); });
            y += 40;
          }
          if (current && (rentsHome || ownsHome)) {
            if (ui.button("refuseRelocation" + std::to_string(job.id), {x, y, width, 32},
                          t("structure.refuse")))
              act([&] { w.replyHomeRemoval(w.player, job.id, false); });
            y += 40;
            ui.input("counterRelocation" + std::to_string(job.id), {x, y, width, 32},
                     relocationCounter, true);
            y += 40;
            if (rentsHome) {
              if (ui.button("sendMovingCounter" + std::to_string(job.id), {x, y, width, 32},
                            t("housing.counter_moving")))
                act([&] {
                  w.counterHomeRemovalMovingCosts(w.player, job.id,
                                                  constructionOfferAmount(relocationCounter));
                });
              y += 40;
            }
            if (ownsHome) {
              if (ui.button("sendBuyoutCounter" + std::to_string(job.id), {x, y, width, 32},
                            t("housing.counter_buyout")))
                act([&] {
                  w.counterHomeRemoval(w.player, job.id, constructionOfferAmount(relocationCounter));
                });
              y += 40;
            }
          }
          if (job.movingDemand >= 0)
            y = ui.wrap(x, y, width, t("housing.counter_moving") + " · " + money(job.movingDemand),
                        13, hex(0xe0bc76)) + 10;
          for (auto [who, demand] : job.demands)
            if (who != job.offeredTenant || w.residents[who].account == job.offeredOwner ||
                job.movingDemand < 0)
              y = ui.wrap(x, y, width,
                          w.displayName(who, locale.language) + " · " + t("structure.counter") +
                              " " + money(demand),
                          13, hex(0xe0bc76)) + 10;
          y = homeEvictionPanel(x, y, width, job, current);
          if (job.actor == w.player) {
            auto [input, fresh] = relocationInputs.try_emplace(job.id);
            if (fresh)
              input->second = {std::to_string(job.offer),
                               std::to_string(job.ownerOffer < 0 ? home.price : job.ownerOffer),
                               std::to_string(job.replacement + 1)};
            const char *labels[] = {"housing.relocation_offer", "structure.buyout",
                                    "structure.replacement"};
            for (int field = 0; field < 3; ++field) {
              ui.text(x, y, t(labels[field]), 13, hex(0xaabec0));
              y += 24;
              ui.input("relocationField" + std::to_string(job.id) + "-" + std::to_string(field),
                       {x, y, width, 32}, input->second[field], true);
              y += 40;
            }
            if (ui.button("reviseRelocation" + std::to_string(job.id), {x, y, width, 32},
                          t("structure.revise")))
              act([&] {
                w.reviseHomeRemoval(w.player, job.id, std::stoll(input->second[0]),
                                    std::stoll(input->second[1]), std::stoi(input->second[2]) - 1);
              });
            y += 40;
            if (ui.button("cancelRelocation" + std::to_string(job.id), {x, y, width, 32},
                          t("structure.withdraw")))
              act([&] { w.cancelHomeRemoval(w.player, job.id); });
            y += 40;
            if (current && ui.button("fundRemoval" + std::to_string(job.id), {x, y, width, 32},
                                     t("build.fund")))
              act([&] { w.fundHomeRemoval(w.player, job.id); });
            y += 40;
          }
        } else {
          if (job.evictionIncident != none)
            y = homeEvictionPanel(x, y, width, job, false);
          if (job.replacement != none && (job.actor == w.player || job.offeredTenant == w.player)) {
            y = housingRelocationAddress(x, y, width, job.replacement);
            if (w.homeRelocationPending(job.id)) {
              y = ui.wrap(x, y, width, t("housing.move_pending"), 13, hex(0xd9a081)) + 8;
              if (job.offeredTenant == w.player) {
                if (ui.button("resumeHomeMove" + std::to_string(job.id), {x, y, width, 32},
                              t("housing.resume_move")))
                  act([&] {
                    w.resumeHomeRelocation(w.player, job.id);
                    paused = false;
                  });
                y += 40;
              }
            }
          }
          if (job.state == ProjectState::Completed)
            continue;
          ui.text(x, y,
                  std::to_string(int(100 * (1 - job.remaining / job.total))) + "% · " +
                      t(job.supplied ? "build.materials_ready" : "build.materials_wait"),
                  13, hex(0x9cbdab));
          y += 28;
          if (const char *hold = w.homeRemovalHold(job.id))
            y = ui.wrap(x, y, width, t(hold), 13, hex(0xd9a081)) + 10;
          else if (!job.blocked.empty())
            y = ui.wrap(x, y, width, t(job.blocked), 13, hex(0xd9a081)) + 10;
          if (job.worker == none && w.residents[w.player].role == Role::Builder &&
              ui.button("housingWork" + std::to_string(job.id), {x, y, width, 32},
                        t("action.accept")))
            act([&] {
              w.assignHousingWork(w.player, job.id);
              paused = false;
            });
          y += 40;
          if (job.worker == w.player)
            y = leadConstructionPanel(x, y, width, CrewContractKind::Housing, job.id);
        }
      }
    ui.text(x, y, t("ownership.title"), 19, hex(0xa5cbb9));
    y += 30;
    y = ui.wrap(x, y, width, w.displayName(w.dormOwner, locale.language), 16, hex(0xd8e4df)) + 12;
    if (w.player == w.dormOwner) {
      if (ui.button("listDorm", {x, y, width, 34},
                    t(w.governance.askingPrice > 0 ? "ownership.withdraw" : "ownership.list")))
        act([&] {
          w.listDorm(w.player, w.governance.askingPrice > 0 ? 0 : w.dormValuation() * 2);
        });
      y += 42;
      if (selected != w.player &&
          ui.button("nominateDorm", {x, y, width, 34}, t("ownership.nominate")))
        act([&] { w.nominateSuccessor(w.player, selected); });
      y += 42;
    } else if (w.governance.askingPrice > 0) {
      y = ui.wrap(x, y, width, t("ownership.price") + " " + money(w.governance.askingPrice), 14,
                  hex(0xc6bc91)) +
          8;
      if (ui.button("buyDorm", {x, y, width, 34}, t("ownership.buy")))
        act([&] { w.buyDorm(w.player); });
      y += 42;
    } else {
      y = ui.wrap(x, y, width, t("ownership.unlisted"), 14, hex(0x98aeb1)) + 12;
    }
    if (w.governance.successor == w.player &&
        ui.button("succeedDorm", {x, y, width, 34}, t("ownership.accept")))
      act([&] { w.acceptSuccession(w.player); });
    y += 42;
    if (w.player != w.dormOwner &&
        (!w.residents[w.dormOwner].alive || w.residents[w.dormOwner].surrendered)) {
      y = ui.wrap(x, y, width, t("ownership.force_warning"), 13, hex(0xdca081)) + 10;
      if (ui.button("seizeDorm", {x, y, width, 34}, t("ownership.seize")))
        act([&] { w.seizeDorm(w.player); });
      y += 46;
    }
    ui.text(x, y, t("manage.treasury"), 13, hex(0x91a7ab));
    ui.text(x, y + 28, money(w.accounts[w.dormAccount].balance), 29, hex(0xa5cbb9));
    y += 76;
    if (w.config.layoutVersion > 1) {
      auto l = w.layout(currentFloor);
      int fw = int(l.halfWidth() * 2), fd = int(l.halfDepth() * 2);
      ui.text(x, y, std::to_string(fw) + " × " + std::to_string(fd) + " m", 19, hex(0xa5cbb9));
      y += 33;
      if (l.deck && (w.player == w.dormOwner || w.config.mode == Mode::Cheat)) {
        if (expansionFloor != currentFloor) {
          expansionFloor = currentFloor;
          surveyedExpansion.reset();
          expansionWidth = std::to_string(std::min(2048, fw + 16));
          expansionDepth = std::to_string(fd);
        }
        y = ui.wrap(x, y, width, t("structure.expansion_size"), 13, hex(0x9fb4b7)) + 8;
        bool changed = ui.input("expansionWidth", {x, y, width / 2 - 6, 32}, expansionWidth, true);
        changed |= ui.input("expansionDepth", {x + width / 2 + 6, y, width / 2 - 6, 32},
                            expansionDepth, true);
        if (changed)
          surveyedExpansion.reset();
        y += 42;
        if (ui.button("previewExpansion", {x, y, width, 34}, t("structure.preview_expansion")))
          act([&] {
            int proposedWidth = std::stoi(expansionWidth), proposedDepth = std::stoi(expansionDepth);
            surveyedExpansion = w.surveyExpansion(w.player, currentFloor, proposedWidth, proposedDepth);
          });
        y += 42;
        if (surveyedExpansion && surveyedExpansion->width >= fw && surveyedExpansion->depth >= fd &&
            (surveyedExpansion->width > fw || surveyedExpansion->depth > fd)) {
          y = constructionQuoteSummary(x, y, width, *surveyedExpansion);
          if (ui.button("fundExpansion", {x, y, width, 34},
                        t("build.fund_quote") + " · " + money(surveyedExpansion->budget)))
            act([&] {
              w.commissionExpansion(w.player, currentFloor, surveyedExpansion->width,
                                    surveyedExpansion->depth,
                                    &*surveyedExpansion);
              surveyedExpansion.reset();
              notify(t("build.commissioned"));
            });
          y += 42;
        }
      }
      for (auto &p : w.expansions)
        if (p.floor == currentFloor ||
            (p.cancelled && w.usableConstructionMaterials(p.material) &&
             (w.residents[w.player].jobSite == p.workshop ||
              w.controlsConstructionFunds(w.player, p.owner)))) {
          ui.text(x, y,
                  t(p.cancelled ? "structure.cancelled"
                    : p.complete ? "build.complete" : "build.progress") + " " +
                      std::to_string(int(100 * (1 - p.remaining / p.totalWork))) + "%",
                  15, hex(0xa8c7ac));
          y += 30;
          y = ui.wrap(x, y, width,
                      std::to_string(p.width) + " × " + std::to_string(p.depth) + " m",
                      13, hex(0x9fb4b7)) + 8;
          y = constructionRecoveryPanel(x, y, width, CrewContractKind::Expansion, p.id);
          y = constructionSettlementPanel(x, y, width, CrewContractKind::Expansion, p.id);
          if (!p.complete && p.worker == none && w.residents[w.player].role == Role::Builder &&
              ui.button("buildTake" + std::to_string(p.id), {x, y, width, 32}, t("build.work")))
            act([&] {
              w.assignExpansion(w.player, p.id);
              paused = false;
            });
          if (!p.complete && p.worker == w.player)
            y = leadConstructionPanel(x, y, width, CrewContractKind::Expansion, p.id);
          y += 42;
        }
    }
    if (w.player == w.dormOwner && ui.button("dividend", {x, y, width, 36}, t("action.dividend")))
      act([&] { w.pay(w.dormAccount, w.residents[w.player].account, 100000, "owner-dividend"); });
    y += 50;
    y = ui.wrap(x, y, width, t("manage.consent"), 14, hex(0x91a7ab)) + 20;
    int n = 0;
    for (auto &f : w.facilities)
      if (!f.demolished && f.floor == currentFloor) {
        ui.text(x, y, t(facilityKey(f.kind)), 17, hex(0xdce4de));
        y += 30;
        if (f.askingPrice > 0 && ui.button("buyfac" + std::to_string(f.id), {x, y, width, 34},
                                           t("action.buy") + " · " + money(f.askingPrice)))
          act([&] { w.buyFacility(w.player, f.id); });
        y += 43;
        if (ui.button("propose" + std::to_string(f.id), {x, y, width, 34}, t("manage.propose")))
          act([&] { w.proposeProject(w.player, f.id, false, 100000); });
        y += 43;
        bool lockers = f.kind == FacilityKind::Locker && w.storageFacilityBusy(f.id);
        bool leased = w.leasedWorkspaces.contains(f.id);
        if (ui.button("demolish" + std::to_string(f.id), {x, y, width, 32},
                      t(lockers ? "build.notify_lockers"
                        : leased ? "build.negotiate_lease"
                                 : "build.demolish")))
          act([&] {
            if (leased || lockers)
              w.proposeLeasedDemolition(w.player, f.id, 150000);
            else
              w.proposeProject(w.player, f.id, true, 150000);
          });
        y += 40;
         if (f.manager == w.player || f.owner == w.residents[w.player].account ||
            (w.player == w.dormOwner && f.owner == w.dormAccount) ||
            w.directsCompany(w.player, w.companyForAccount(w.operatingAccount(f.id)))) {
          ui.text(x, y, t("repair.condition") + " " + std::to_string(int(f.condition * 100)) + "%",
                  13, hex(0xa9c2b5));
          y += 27;
           if (f.condition < .99f && ui.button("repairOrder" + std::to_string(f.id),
                                               {x, y, width, 30}, t("repair.survey")))
             act([&] {
               repairDraft = RepairDraft{w.player, f.id, w.surveyRepair(w.player, f.id)};
               scrollOffset = 0;
             });
           y += 38;
          ui.text(x, y,
                  t("business.stock") + " " + std::to_string(f.stock) + " · " +
                      money(w.accounts[w.operatingAccount(f.id)].balance),
                  14, hex(0xa9c2b5));
          y += 30;
          ui.text(x, y, t("business.waste") + " " + std::to_string(f.waste), 13, hex(0xb9bf94));
          y += 27;
          if (f.waste > 0 && ui.button("wasteNow" + std::to_string(f.id), {x, y, width, 30},
                                       t("business.collect_waste")))
            act([&] { w.requestWaste(w.player, f.id); });
          y += 38;
          ui.text(x, y,
                  t("business.price") + " " + money(f.price) + " / " + t("business.wage") + " " +
                      money(f.wageOffer),
                  12, hex(0xc9b78e));
          y += 27;
          if (ui.button("priceDown" + std::to_string(f.id), {x, y, width / 2 - 4, 30},
                        t("business.cheaper")))
            act([&] {
              w.setBusiness(w.player, f.id, std::max(Money(0), f.price - f.price / 10 - 1),
                            f.wageOffer, f.hiring, f.autoRestock);
            });
          if (ui.button("priceUp" + std::to_string(f.id), {x + width / 2 + 4, y, width / 2 - 4, 30},
                        t("business.dearer")))
            act([&] {
              w.setBusiness(w.player, f.id, f.price + f.price / 10 + 1, f.wageOffer, f.hiring,
                            f.autoRestock);
            });
          y += 38;
          if (ui.button("hireToggle" + std::to_string(f.id), {x, y, width, 30},
                        t(f.hiring ? "business.hiring_on" : "business.hiring_off")))
            act([&] {
              w.setBusiness(w.player, f.id, f.price, f.wageOffer, !f.hiring, f.autoRestock);
            });
          y += 38;
          if (ui.button("restockToggle" + std::to_string(f.id), {x, y, width, 30},
                        t(f.autoRestock ? "business.stock_on" : "business.stock_off")))
            act([&] {
              w.setBusiness(w.player, f.id, f.price, f.wageOffer, f.hiring, !f.autoRestock);
            });
          y += 38;
          if (ui.button("stockNow" + std::to_string(f.id), {x, y, width, 30},
                        t("business.order_stock")))
            act([&] { w.requestStock(w.player, f.id, 1000); });
          y += 38;
          ui.text(x, y, hoursLabel(f.opensAt, f.openHours), 13, hex(0xadc1bc));
          y += 26;
          if (ui.button("hours" + std::to_string(f.id), {x, y, width, 30},
                        t(f.openHours == 24 ? "facility.daytime" : "facility.all_day")))
            act([&] {
              w.setFacilityHours(w.player, f.id, f.openHours == 24 ? 8 : 0,
                                 f.openHours == 24 ? 12 : 24, f.publicAccess);
            });
          y += 38;
          if (ui.button("access" + std::to_string(f.id), {x, y, width, 30},
                        t(f.publicAccess ? "facility.make_private" : "facility.make_public")))
            act([&] {
              w.setFacilityHours(w.player, f.id, f.opensAt, f.openHours, !f.publicAccess);
            });
          y += 38;
        }
        y += 12;
      }
    for (const auto &repair : w.repairs) {
      auto order = w.constructionSettlement(CrewContractKind::Repair, repair.id);
      if (!order || (!w.controlsConstructionFunds(w.player, order->payer) &&
                     !(order->cancelled && w.residents[w.player].jobSite == order->workshop)))
        continue;
      if (order->cancelled && !w.usableConstructionMaterials(order->material))
        continue;
      const auto &f = w.facilities[repair.facility];
      y = ui.wrap(x, y, width, t("crew.repair") + " · " + t(facilityKey(f.kind)) + " #" +
                                 std::to_string(f.id + 1),
                  15, hex(0xe0bc76)) + 8;
      y = constructionRecoveryPanel(x, y, width, CrewContractKind::Repair, repair.id);
      y = constructionSettlementPanel(x, y, width, CrewContractKind::Repair, repair.id);
    }
    for (auto &p : w.projects) {
      ui.text(x, y,
              "#" + std::to_string(p.id + 1) + " · " +
                  t(p.cancelled ? "structure.cancelled"
                    : p.state == ProjectState::Completed ? "manage.completed"
                    : p.state == ProjectState::Working ? "manage.working"
                    : p.state == ProjectState::Funded  ? "manage.funded"
                                                       : "manage.pending"),
              14, hex(0xa5cbb9));
      y += 30;
      y = constructionRecoveryPanel(x, y, width, CrewContractKind::Facility, p.id);
      y = constructionSettlementPanel(x, y, width, CrewContractKind::Facility, p.id);
      if (const char *hold = w.facilityDemolitionHold(p.id))
        y = ui.wrap(x, y, width, t(hold), 13, hex(0xd9a081)) + 10;
      else if (!p.blocked.empty())
        y = ui.wrap(x, y, width, t(p.blocked), 13, hex(0xd9a081)) + 10;
      if (p.requiresMaterials()) {
        ui.text(x, y, t(p.materialsDelivered ? "build.materials_ready" : "build.materials_wait"),
                13, hex(0xb1c9bd));
        y += 27;
      }
      if (p.state == ProjectState::AwaitingConsent) {
        const auto &facility = w.facilities[p.facility];
        auto key = std::to_string(p.id);
        y = ui.wrap(x, y, width,
                    t("build.notice") + " · " + t(facilityKey(facility.kind)) + " #" +
                        std::to_string(facility.id + 1) + " · " + t("status.floor") + " " +
                        std::to_string(facility.floor + 1),
                    15, hex(0xe0bc76)) + 8;
        y = constructionQuoteSummary(x, y, width,
                                     {w.projectPayer(p.id), p.source, p.budget, 0, p.materials,
                                      p.remaining, facility.pos});
        if (!w.projectNoticeCurrent(p.id)) {
          y = ui.wrap(x, y, width, t("build.notice_changed"), 13, hex(0xd9a081)) + 8;
          if (p.owner == w.player &&
              ui.button("renewProjectNotice" + key, {x, y, width, 32}, t("build.renew_notice")))
            act([&] { w.offerCompensation(w.player, p.id, p.offer); });
          y += 40;
          continue;
        }
        y = ui.wrap(x, y, width, t("build.compensation_total") + " · " + money(p.compensation), 13,
                    hex(0x9fb6ba)) + 9;
        if (facility.kind == FacilityKind::Locker && w.storageFacilityBusy(p.facility))
          y = ui.wrap(x, y, width, t("build.locker_clearance"), 13, hex(0xd9a081)) + 8;
        bool buyout = p.demolition && facility.owner != w.projectPayer(p.id);
        if (buyout)
          y = ui.wrap(x, y, width,
                      t("build.owner_buyout") + " · " + shareholderName(facility.owner) + " · " +
                          money(p.ownerBuyout),
                      13, hex(0xb9cfc4)) + 8;
        if (p.noticedLease != none) {
          const auto &lease = w.workspaceLeases[p.noticedLease];
          y = ui.wrap(x, y, width,
                      t("build.lease_offer") + " · " + w.companies[lease.company].name + " · " +
                          money(p.leaseOffer),
                      13, hex(0xb9cfc4)) + 8;
          y = ui.wrap(x, y, width,
                      t(p.leaseAccepted ? "build.lease_accepted"
                        : p.leaseRefused ? "build.notice_refused"
                                         : "build.lease_consent_required"),
                      13, hex(0x9fb6ba)) + 8;
          if (p.leaseDemand >= 0)
            y = ui.wrap(x, y, width, t("structure.counter") + " · " + money(p.leaseDemand),
                        13, hex(0xd9a081)) + 8;
          if (p.leaseRepresentative == w.player) {
            if (ui.button("acceptProjectLease" + key, {x, y, width, 32},
                          t(p.leaseAccepted ? "build.refuse_offer" : "build.accept_lease")))
              act([&] { w.replyProjectLease(p.id, w.player, !p.leaseAccepted); });
            y += 38;
            if (!p.leaseAccepted) {
              if (ui.button("refuseProjectLease" + key, {x, y, width, 32}, t("build.refuse_offer")))
                act([&] { w.replyProjectLease(p.id, w.player, false); });
              y += 38;
              ui.input("leaseCounterAmount" + key, {x, y, width, 32}, projectLeaseCounter, true);
              y += 38;
              if (ui.button("counterProjectLease" + key, {x, y, width, 32}, t("structure.counter")))
                act([&] {
                  w.replyProjectLease(p.id, w.player, false,
                                      constructionOfferAmount(projectLeaseCounter));
                });
              y += 40;
            }
          }
        }
        if (p.owner == w.player && (buyout || p.noticedLease != none)) {
          if (projectPropertyDraft != p.id) {
            if (ui.button("openProjectTerms" + key, {x, y, width, 32}, t("build.revise_terms"))) {
              projectPropertyDraft = p.id;
              projectBuyout = std::to_string(p.ownerBuyout);
              projectLeaseOffer = std::to_string(p.leaseOffer);
            }
            y += 38;
          } else {
            if (buyout) {
              y = ui.wrap(x, y, width, t("build.owner_buyout"), 13, hex(0xb9cfc4)) + 6;
              ui.input("propertyBuyout" + key, {x, y, width, 32}, projectBuyout, true);
              y += 38;
            }
            if (p.noticedLease != none) {
              y = ui.wrap(x, y, width, t("build.lease_offer"), 13, hex(0xb9cfc4)) + 6;
              ui.input("propertyLeaseOffer" + key, {x, y, width, 32}, projectLeaseOffer, true);
              y += 38;
            }
            if (ui.button("reviseProjectTerms" + key, {x, y, width, 32}, t("build.revise_terms")))
              act([&] {
                w.reviseProjectPropertyOffer(w.player, p.id, constructionOfferAmount(projectBuyout),
                                             constructionOfferAmount(projectLeaseOffer));
                projectPropertyDraft = none;
              });
            y += 40;
          }
        }
        ui.text(x, y,
                t("build.consent") + " " + std::to_string(p.consented.size()) + " / " +
                    std::to_string(p.affected.size()),
                13, hex(0x9fb6ba));
        y += 28;
        if (p.affected.contains(w.player)) {
          y = ui.wrap(x, y, width, t("build.notice_offer") + " · " + money(p.offer), 13,
                      hex(0xb9cfc4)) + 8;
          if (!p.consented.contains(w.player)) {
            if (ui.button("consent" + key, {x, y, width, 32}, t("build.consent_yes")))
              act([&] { w.consentProject(p.id, w.player); });
            y += 38;
          }
          if (p.refused.contains(w.player))
            y = ui.wrap(x, y, width, t("build.notice_refused"), 13, hex(0xd9a081)) + 8;
          else {
            if (ui.button("refuseProjectNotice" + key, {x, y, width, 32}, t("build.refuse_offer")))
              act([&] { w.replyProjectNotice(p.id, w.player, false); });
            y += 38;
          }
          if (auto demand = p.demands.find(w.player); demand != p.demands.end())
            y = ui.wrap(x, y, width, t("structure.counter") + " · " + money(demand->second),
                        13, hex(0xb9cfc4)) + 8;
          ui.input("counterProjectNotice" + key, {x, y, width, 32}, projectCounter, true);
          y += 38;
          if (ui.button("sendProjectCounter" + key, {x, y, width, 32}, t("structure.counter")))
            act([&] { w.counterProjectNotice(p.id, w.player, constructionOfferAmount(projectCounter)); });
          y += 40;
        }
        if (p.owner == w.player) {
          Money revised = std::min(p.offer * 2, Money(1000000000));
          for (Id who : p.refused) {
            std::string detail = w.displayName(who, locale.language) + " · " + t("build.notice_refused");
            if (auto demand = p.demands.find(who); demand != p.demands.end()) {
              detail += " · " + money(demand->second);
              revised = std::max(revised, demand->second);
            }
            y = ui.wrap(x, y, width, detail, 13, hex(0xd9a081)) + 8;
          }
          if (revised > p.offer) {
            if (ui.button("offer" + key, {x, y, width, 32}, t("build.offer") + " · " + money(revised)))
              act([&] { w.offerCompensation(w.player, p.id, revised); });
            y += 40;
          }
        }
        if (p.owner == w.player &&
            ui.button("fund" + key, {x, y, width, 32}, t("build.fund")))
          act([&] { w.fundProject(p.id, w.player); });
        y += 40;
      }
      if (p.state == ProjectState::Funded && w.residents[w.player].role == Role::Builder &&
          ui.button("takeProject" + std::to_string(p.id), {x, y, width, 32}, t("build.work")))
        act([&] {
          w.assignBuilder(p.id, w.player);
          paused = false;
        });
      if (p.state == ProjectState::Working && p.worker == w.player)
        y = leadConstructionPanel(x, y, width, CrewContractKind::Facility, p.id);
      y += 44;
    }
    return y;
  }
  void sidebar() {
    float width = 440, x = ui.width - width - 20 + (1 - drawerSlide) * 480, y = 86;
    ui.fill({x, y, width, float(ui.height) - y - 84}, hex(0x11151b, .98f), 10);
    ui.text(x + 22, y + 18, t("hud.menu"), 20, hex(0xf0f2f4));
    if (ui.button("drawerClose", {x + width - 54, y + 12, 34, 32}, "×"))
      drawerOpen = false;
    const char *keys[] = {"nav.life",   "nav.facilities", "nav.work",    "nav.housing",
                          "nav.manage", "hud.journal",    "hud.settings"};
    for (int i = 0; i < 7; ++i) {
      float bx = x + 16 + (i % 4) * 102, by = y + 57 + (i / 4) * 37;
      if (ui.button("drawerTab" + std::to_string(i), {bx, by, 98, 32}, t(keys[i]), false,
                    tab == i)) {
        tab = i;
        scrollOffset = 0;
        ui.blur();
      }
    }
    Rect content{x + 22, y + 145, width - 44, float(ui.height) - y - 247};
    if (ui.hit(content) && ui.scroll != 0)
      scrollOffset = std::max(0.f, scrollOffset - float(ui.scroll) * 52);
    ui.clip(content);
    float start = content.y - scrollOffset, bottom = start;
    if (tab == 0)
      bottom = lifePanel(content.x, start, content.w);
    if (tab == 1)
      bottom = facilityPanel(content.x, start, content.w);
    if (tab == 2)
      bottom = workPanel(content.x, start, content.w);
    if (tab == 3)
      bottom = housingPanel(content.x, start, content.w);
    if (tab == 4 && reviewingStructure()) {
      bottom = managementPanel(content.x, bottom, content.w);
    } else if (tab == 4) {
      auto &w = *world;
      bottom =
          ui.wrap(content.x, bottom, content.w,
                  t("hud.population") + "  " + std::to_string(cachedLiving) + "   ·   " +
                      t("hud.happiness") + "  " + std::to_string(int(cachedHappiness * 100)) + "%",
                  15, hex(0x8db9a8)) +
          14;
      bottom = ui.wrap(content.x, bottom, content.w,
                       timeLabel(w.time) + " · " + t("status.waiting") + " " + number(cachedQueued),
                       14, hex(0xa0abb5)) +
               18;
      bottom = managementPanel(content.x, bottom, content.w);
    }
    if (tab == 5) {
      for (auto it = world->news.rbegin(); it != world->news.rend(); ++it) {
        std::string label = t(it->key);
        bool privateCrime = it->key.starts_with("crime.") || it->key == "physics.shoved";
        if ((!privateCrime || world->config.mode == Mode::Cheat) && it->subject >= 0 &&
            std::size_t(it->subject) < world->names.size())
          label += " · " + world->displayName(it->subject, locale.language);
        bottom = ui.wrap(content.x, bottom, content.w, label, 15, hex(0xc2c8cf)) + 18;
      }
    }
    if (tab == 6) {
      bottom =
          ui.wrap(content.x, bottom, content.w, t("hud.settings_help"), 16, hex(0xc2c8cf)) + 24;
      for (int i = 0; i < 3; ++i) {
        const char *lang = i == 0 ? "en" : i == 1 ? "fr" : "zh";
        if (ui.button("settingsLang" + std::to_string(i), {content.x + i * 130, bottom, 120, 36},
                      i == 0   ? "English"
                      : i == 1 ? "Français"
                               : "中文",
                      false, locale.language == lang))
          locale.language = lang;
      }
      bottom += 54;
      ui.text(content.x, bottom, t("audio.title"), 19, hex(0xa5cbb9));
      bottom += 33;
      auto volume = [&](const char *key, float &value) {
        ui.text(content.x, bottom,
                t(key) + " · " + std::to_string(int(std::round(value * 100))) + "%", 14,
                hex(0xc2c8cf));
        bottom += 25;
        if (ui.button(std::string(key) + "Minus", {content.x, bottom, 50, 30}, "−"))
          value = std::max(0.f, value - .1f);
        ui.fill({content.x + 62, bottom + 12, content.w - 124, 6}, hex(0x2b3b3b), 3);
        ui.fill({content.x + 62, bottom + 12, (content.w - 124) * value, 6}, hex(0xa5cbb9), 3);
        if (ui.button(std::string(key) + "Plus", {content.x + content.w - 50, bottom, 50, 30}, "+"))
          value = std::min(1.f, value + .1f);
        bottom += 42;
      };
      volume("audio.master", preferences.audio.master);
      volume("audio.effects", preferences.audio.effects);
      volume("audio.ambience", preferences.audio.ambience);
      if (ui.button("audioMute", {content.x, bottom, content.w, 34},
                    t(preferences.audio.muted ? "audio.unmute" : "audio.mute"), false,
                    preferences.audio.muted))
        preferences.audio.muted = !preferences.audio.muted;
      bottom += 44;
      if (ui.button(
              "audioFocus", {content.x, bottom, content.w, 34},
              t(preferences.audio.muteUnfocused ? "audio.background_off" : "audio.background_on"),
              false, preferences.audio.muteUnfocused))
        preferences.audio.muteUnfocused = !preferences.audio.muteUnfocused;
      bottom += 44;
      if (!audio.available()) {
        bottom =
            ui.wrap(content.x, bottom, content.w,
                    t(audioEnabled ? "audio.unavailable" : "audio.disabled"), 13, hex(0xc5aa83)) +
            12;
        if (audioEnabled &&
            ui.button("audioRetry", {content.x, bottom, content.w, 32}, t("audio.retry")))
          audio.start();
        if (audioEnabled)
          bottom += 42;
      }
      ui.text(content.x, bottom, t("preferences.camera"), 19, hex(0xa5cbb9));
      bottom += 32;
      ui.text(content.x, bottom,
              t("preferences.fov") + " · " + std::to_string(int(preferences.fov)) + "°", 14,
              hex(0xc2c8cf));
      bottom += 26;
      if (ui.button("fovMinus", {content.x, bottom, content.w / 2 - 5, 32}, "−"))
        preferences.fov = std::max(55.f, preferences.fov - 5);
      if (ui.button("fovPlus", {content.x + content.w / 2 + 5, bottom, content.w / 2 - 5, 32}, "+"))
        preferences.fov = std::min(100.f, preferences.fov + 5);
      bottom += 43;
      ui.text(content.x, bottom,
              t("preferences.sensitivity") + " · " +
                  std::to_string(int(std::round(preferences.sensitivity / .0025f * 100))) + "%",
              14, hex(0xc2c8cf));
      bottom += 26;
      if (ui.button("lookMinus", {content.x, bottom, content.w / 2 - 5, 32}, "−"))
        preferences.sensitivity = std::max(.0006f, preferences.sensitivity - .0002f);
      if (ui.button("lookPlus", {content.x + content.w / 2 + 5, bottom, content.w / 2 - 5, 32},
                    "+"))
        preferences.sensitivity = std::min(.006f, preferences.sensitivity + .0002f);
      bottom = ui.wrap(content.x, bottom + 48, content.w, t("preferences.saved_help"), 12,
                       hex(0x8d99a5)) +
               25;
      if (ui.button("settingsSaveBrowser", {content.x, bottom, content.w, 38},
                    t("save.browser_save")))
        openSaves(true);
      bottom += 54;
      if (!world->importReport.empty()) {
        if (ui.button("importReportAgain", {content.x, bottom, content.w, 38},
                      t("import.summary"))) {
          importOpen = importSummary = true;
          importWasPaused = paused;
          paused = true;
          ui.blur();
        }
        bottom += 54;
      }
      ui.text(content.x, bottom, t("hud.draw_distance"), 16, hex(0xf0f2f4));
      bottom += 34;
      for (int i = 0; i < 3; ++i) {
        int count = i == 0 ? 32 : i == 1 ? 96 : 192;
        if (ui.button("renderFloors" + std::to_string(count),
                      {content.x + i * 130, bottom, 120, 36}, std::to_string(count), false,
                      visibleFloors == count))
          visibleFloors = count;
      }
      bottom += 55;
      bool skinEnabled = ui.enabled;
      ui.enabled = skinEnabled && !renderer->software;
      if (ui.button("gpuSkinningSetting", {content.x, bottom, content.w, 38},
                    t(gpuSkinning && !renderer->software ? "graphics.gpu_skinning"
                                                         : "graphics.cpu_skinning")))
        gpuSkinning = !gpuSkinning;
      ui.enabled = skinEnabled;
      bottom = ui.wrap(content.x, bottom + 52, content.w, t("graphics.skinning_help"), 14,
                       hex(0x8d99a5)) +
               24;
      bottom =
          ui.wrap(content.x, bottom, content.w, t("hud.graphics_help"), 14, hex(0x8d99a5)) + 24;
      if (ui.button("cutaway", {content.x, bottom, content.w, 38},
                    t(cutaway ? "hud.cutaway_on" : "hud.cutaway_off"), false, cutaway)) {
        cutaway = !cutaway;
        nextInstances = 0;
      }
      bottom += 54;
      if (ui.button("settingsGuide", {content.x, bottom, content.w, 40}, t("help.open")))
        helpOpen = true;
      bottom += 60;
      if (ui.button("settingsCamera", {content.x, bottom, content.w, 40},
                    t(firstPerson ? "action.observe" : "action.possess"))) {
        setFirstPerson(!firstPerson);
        drawerOpen = false;
      }
      bottom += 60;
    }
    ui.clip({0, 0, float(ui.width), float(ui.height)});
    float extent = std::max(content.h, bottom - start + 20),
          maximum = std::max(0.f, extent - content.h);
    scrollOffset = std::clamp(scrollOffset, 0.f, maximum);
    if (maximum > 0) {
      float thumb = std::max(24.f, content.h * content.h / extent);
      ui.fill({x + width - 8, content.y + (content.h - thumb) * scrollOffset / maximum, 3, thumb},
              hex(0x82968f), 1);
    }
  }
  void toolbar() {
    auto &w = *world;
    float h = float(ui.height), width = float(ui.width);
    ui.fill({0, h - 58, width, 58}, hex(0x11151b, .99f));
    ui.line(0, h - 58, width, h - 58, hex(0x333c47));
    if (ui.button("pause", {20, h - 45, 105, 32}, t(paused ? "action.play" : "action.pause"), true))
      paused = !paused;
    for (int i = 0; i < 3; ++i) {
      int val = i == 0 ? 1 : i == 1 ? 10 : 100;
      if (ui.button("speed" + std::to_string(i), {138.f + i * 49, h - 45, 44, 32},
                    std::to_string(val) + "x", false, speed == val))
        speed = float(val);
    }
    if (ui.button("slotminus", {width - 472, h - 45, 30, 32}, "−"))
      slot = std::max(1, slot - 1);
    ui.text(width - 432, h - 37, t("save.slot") + " " + std::to_string(slot), 14, hex(0xb7c5c4));
    if (ui.button("slotplus", {width - 330, h - 45, 30, 32}, "+"))
      slot = std::min(8, slot + 1);
    if (ui.button("save", {width - 287, h - 45, 84, 32}, t("nav.save")))
      act([&] { openSaves(true); });
    if (ui.button("load", {width - 193, h - 45, 84, 32}, t("nav.load")))
      act([&] { openSaves(false); });
    if (ui.button("menu", {width - 99, h - 45, 82, 32}, t("nav.menu"))) {
      menu = true;
      phone = false;
      setFirstPerson(false);
    }
  }
  void worldLabels() {
    if (!world || !firstPerson || phone || helpOpen)
      return;
    auto m = camera();
    auto eye = world->position(selected);
    auto label = [&](Vec3 p, const std::string &text, Color c) {
      float cw = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
      if (cw <= .1f)
        return;
      float x = (m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12]) / cw;
      float y = (m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13]) / cw;
      x = (x + 1) * ui.width * .5f;
      y = (y + 1) * ui.height * .5f;
      float width = std::min(230.f, ui.textWidth(text, 13) + 20);
      if (x - width / 2 < 12 || x + width / 2 > ui.width - (drawerOpen ? 480 : 16) || y < 90 ||
          y > ui.height - 155)
        return;
      ui.fill({x - width / 2, y, width, 27}, hex(0x10232a, .92f), 4);
      ui.text(x - width / 2 + 10, y + 5, text, 13, c);
    };
    for (auto &f : world->facilities)
      if (f.floor == currentFloor && length(f.pos - eye) < 45)
        label(f.pos + Vec3{0, 2.6f, 0},
              t(facilityKey(f.kind)) + " · " + std::to_string(int(length(f.pos - eye))) + " m",
              hex(0xe4c38a));
    for (int i = 0; i < world->layout().ladderCount(); ++i) {
      auto p = world->layout().ladder(i, currentFloor * 3.f);
      if (length(p - eye) < 45)
        label(p + Vec3{0, 2.2f, 0},
              t("ladder.label") + " · " + std::to_string(int(length(p - eye))) + " m",
              hex(0xc3ddcf));
    }
  }
  void viewportHUD() {
    auto &w = *world;
    auto &r = w.residents[selected];
    float width = ui.width, h = ui.height;
    ui.fill({20, 20, 272, 52}, hex(0x10141a, .84f), 8);
    ui.text(36, 29, "MEGA / " + t("status.floor") + " " + std::to_string(currentFloor + 1), 15,
            hex(0xe8ecf0));
    int minutes = int(w.time / 60) % 1440;
    char clock[32];
    std::snprintf(clock, sizeof(clock), "%02d:%02d", minutes / 60, minutes % 60);
    ui.text(36, 50,
            std::string(clock) + "  ·  " +
                t(w.looseBodies.contains(r.id) ? "physics.falling" : activityKey(r.activity)),
            12, hex(0xa0abb5));
    if (ui.button("hudPause", {width - 326, 20, 98, 38},
                  t(paused ? "action.play" : "action.pause")))
      paused = !paused;
    if (ui.button("hudGuide", {width - 220, 20, 44, 38}, "H"))
      helpOpen = true;
    if (ui.button("hudMenu", {width - 168, 20, 148, 38}, t("hud.menu") + "  [Tab]", false,
                  drawerOpen)) {
      drawerOpen = !drawerOpen;
      mouseLocked = false;
      glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    }
    if (!w.activeFires.empty()) {
      bool danger = w.fireDangerAt(w.position(selected)) > .04f;
      if (ui.button("buildingAlarm", {20, 84, std::min(440.f, width - 40), 34},
                    t(w.smokeAt(w.position(selected)) > .03f ? "fire.smoke_warning"
                      : danger                               ? "fire.danger"
                                                             : "fire.alarm") +
                        " · " + std::to_string(w.activeFires.size()),
                    danger)) {
        emergencyScreen = true;
        securityScreen = false;
        tab = 0;
        scrollOffset = 0;
        drawerOpen = true;
        mouseLocked = false;
        glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
      }
    }
    if (!firstPerson) {
      if (ui.button("floorDown", {310, 20, 36, 38}, "−")) {
        currentFloor = std::max(0, currentFloor - 1);
        observerHeight = 0;
      }
      if (ui.button("floorUp", {352, 20, 36, 38}, "+")) {
        currentFloor = std::min(w.config.floors - 1, currentFloor + 1);
        observerHeight = 0;
      }
      if (ui.button("entireFloor", {400, 20, 160, 38}, t("view.entire"))) {
        cameraFocus = {};
        observerHeight = 0;
        cutaway = true;
        nextInstances = 0;
        distance = w.layout(currentFloor).halfWidth() * 2;
        pitch = .95f;
      }
      if (ui.button("returnResident", {568, 20, 180, 38}, t("view.resident"))) {
        cameraFocus = w.position(selected);
        currentFloor = std::clamp(int(cameraFocus.y / 3), 0, w.config.floors - 1);
        observerHeight = 0;
        distance = 10;
        pitch = .12f;
      }
    }
    if (!firstPerson && !drawerOpen && !savesOpen && !importOpen && !helpOpen && !phone) {
      float hintWidth = std::min(width - 40, 720.f), hintY = w.activeFires.empty() ? 84.f : 128.f;
      ui.fill({20, hintY, hintWidth, 34}, hex(0x10141a, .78f), 6);
      ui.text(32, hintY + 10, t("observer.controls"), 12, hex(0xacbfc3));
    }
    // Survival essentials stay visible; finances, jobs and world controls live in the drawer.
    float hudBottom = h - (drawerOpen && tab == 6 ? 62.f : 0.f);
    ui.fill({20, hudBottom - 135, 408, 112}, hex(0x10141a, .87f), 8);
    if (r.vehicle != none) {
      const auto &vehicle = w.vehicles[r.vehicle];
      float vehicleY = (!firstPerson && !drawerOpen && !phone) ? 128.f : 84.f;
      ui.fill({20, vehicleY, 272, 69}, hex(0x111a22), 8);
      ui.text(36, vehicleY + 13,
              t("traffic.fuel") + " " + std::to_string(int(vehicle.fuel)) + " L · " +
                  t("traffic.condition") + " " + std::to_string(int(vehicle.condition * 100)) + "%",
              13, hex(0xa5cbb9));
      ui.text(36, vehicleY + 40, std::to_string(int(std::abs(vehicle.speed) * 3.6f)) + " km/h", 13,
              hex(0xdce5df));
    }
    meter(36, hudBottom - 121, 176, t("life.health"), r.health / 100, hex(0xc6dfd0));
    meter(232, hudBottom - 121, 176, t("life.energy"), r.energy, hex(0xc0d2e5));
    meter(36, hudBottom - 72, 176, t("life.hunger"), r.hunger,
          hex(r.hunger > .8f ? 0xe49b84 : 0xd6b791));
    meter(232, hudBottom - 72, 176, t("life.thirst"), r.thirst,
          hex(r.thirst > .8f ? 0xe49b84 : 0x8eb6d5));
    if (!drawerOpen) {
      if (ui.button("hudLife", {width - 390, h - 61, 112, 38}, t("nav.life"))) {
        tab = 0;
        drawerOpen = true;
      }
      if (ui.button("hudWork", {width - 270, h - 61, 112, 38}, t("nav.work"))) {
        tab = 2;
        drawerOpen = true;
      }
      if (ui.button("hudNet", {width - 150, h - 61, 130, 38}, t("nav.network")))
        openNetwork();
    }
    if (firstPerson && !drawerOpen && !phone && !helpOpen) {
      float cx = width / 2, cy = h / 2;
      ui.fill({cx - 2, cy - 2, 4, 4}, hex(0xffffff, .85f), 2);
      std::string prompt = paused ? t("help.paused") : interactionPrompt();
      float tw = std::min(width - 48, std::min(720.f, ui.textWidth(prompt, 14) + 32));
      float th = ui.wrappedHeight(tw - 32, prompt, 14) + 20;
      float py = hudBottom - 145 - th;
      ui.fill({(width - tw) / 2, py, tw, th}, hex(0x10141a, .85f), 6);
      ui.wrap((width - tw) / 2 + 16, py + 10, tw - 32, prompt, 14, hex(0xd7dee4));
    }
  }
  void helpPanel() {
    auto &w = *world;
    float x = (ui.width - 800) / 2.f, y = (ui.height - 690) / 2.f;
    ui.enabled = true;
    ui.fill({0, 70, float(ui.width), float(ui.height) - 70}, hex(0x090d12, .75f));
    ui.fill({x, y, 800, 690}, hex(0x1a2028, .99f), 12);
    ui.text(x + 30, y + 24, t("help.title"), 29, hex(0xc3ddcf));
    Rect content{x + 30, y + 75, 735, 470};
    if (ui.hit(content) && ui.scroll != 0)
      helpScroll = std::max(0.f, helpScroll - float(ui.scroll) * 48);
    ui.clip(content);
    float start = content.y - helpScroll;
    float line = ui.wrap(content.x, start, content.w, t("help.intro"), 17, hex(0xc4d3d0)) + 25;
    for (auto key : {"help.walk", "help.combat", "help.ladder", "help.camera", "help.services",
                     "help.expansion"})
      line = ui.wrap(content.x, line, content.w, t(key), 16, hex(0xaabfc1)) + 18;
    ui.clip({0, 0, float(ui.width), float(ui.height)});
    float extent = std::max(content.h, line - start), maximum = std::max(0.f, extent - content.h);
    helpScroll = std::clamp(helpScroll, 0.f, maximum);
    if (maximum > 0) {
      float thumb = std::max(24.f, content.h * content.h / extent);
      ui.fill({x + 779, content.y + (content.h - thumb) * helpScroll / maximum, 3, thumb},
              hex(0x6e858b), 1);
    }
    if (ui.button("guideLadder", {x + 30, y + 569, 355, 42}, t("help.to_ladder"), true))
      act([&] {
        auto p = w.position(selected);
        int l = p.z < 0 ? 2 : 0;
        if (w.config.layoutVersion == 1)
          l = 0;
        w.travel(selected, w.layout().landing(l, std::round(p.y / 3) * 3), TaskKind::None, none);
        helpOpen = false;
        setFirstPerson(true);
        paused = false;
        speed = 1;
      });
    if (ui.button("guideReception", {x + 405, y + 569, 365, 42}, t("help.to_reception")))
      act([&] {
        auto f = w.nearest(selected, FacilityKind::Reception);
        if (f != none) {
          w.travel(selected, w.facilities[f].pos + Vec3{0, 0, 1.7f}, TaskKind::None, none);
          helpOpen = false;
          setFirstPerson(true);
          paused = false;
        }
      });
    if (ui.button("guideClose", {x + 30, y + 624, 740, 38}, t("help.close")))
      helpOpen = false;
  }
  void vehiclePanel(float x, float y, float width) {
    auto &w = *world;
    auto &r = w.residents[selected];
    y = ui.wrap(x, y, width, t("vehicle.intro"), 16, hex(0xa4b7b9)) + 20;
    for (auto &v : w.vehicles)
      if (v.askingPrice > 0 || v.owner == r.account ||
          (v.towTruck && r.role == Role::TowDriver && r.employer == v.owner)) {
        std::string id = std::to_string(v.id);
        bool owned = v.owner == r.account ||
                     (v.towTruck && r.role == Role::TowDriver && r.employer == v.owner);
        ui.fill({x, y, width, 145}, hex(0x202730), 8);
        ui.text(x + 16, y + 12, t(vehicleKey(v.kind)), 22, hex(0xe1e6df));
        ui.text(x + 16, y + 46,
                owned ? t(v.towTruck && v.owner != r.account ? "traffic.fleet" : "vehicle.owned")
                      : money(v.askingPrice),
                17, hex(0xa5cbb9));
        ui.text(x + 16, y + 74,
                v.bay == none ? t("vehicle.no_parking")
                              : t("parking.bay") + " #" + std::to_string(v.bay + 1),
                14, hex(0x98b0b4));
        float bx = x + 16;
        if (ui.button("locateVehicle" + id, {bx, y + 105, 160, 30},
                      t(owned ? "vehicle.walk" : "vehicle.dealer")))
          act([&] {
            w.travel(selected, owned ? v.pos : w.facilities[v.dealer].pos + Vec3{1.5f, 0, -2.f},
                     TaskKind::None, none);
            phone = false;
            paused = false;
            currentFloor = 0;
          });
        bx += 174;
        if (!owned) {
          if (ui.button("buyVehicle" + id, {bx, y + 105, 165, 30}, t("action.buy"), true))
            act([&] { w.buyVehicle(selected, v.id); });
        } else {
          if (ui.button("driveVehicle" + id, {bx, y + 105, 165, 30},
                        t(r.vehicle == v.id ? "vehicle.exit" : "vehicle.drive"), true))
            act([&] {
              if (r.vehicle == v.id)
                w.exitVehicle(selected);
              else
                w.enterVehicle(selected, v.id);
              phone = false;
              setFirstPerson(true);
              paused = false;
            });
          bx += 179;
          if (v.bay == none && v.owner == r.account &&
              ui.button("sellVehicle" + id, {bx, y + 105, 150, 30}, t("vehicle.sell")))
            act([&] {
              w.sellVehicle(selected, v.id, w.nearest(selected, FacilityKind::Dealership));
            });
        }
        y += 157;
        if (owned) {
          ui.text(x, y,
                  t("traffic.condition") + " " + std::to_string(int(v.condition * 100)) + "% · " +
                      t("traffic.fuel") + " " + std::to_string(int(v.fuel)) + " L",
                  14, hex(0xa5cbb9));
          y += 30;
          Id shop = w.nearestAt(v.pos, FacilityKind::Workshop);
          if (shop != none) {
            if (v.kind != VehicleKind::Bicycle &&
                ui.button("fuelVehicle" + id, {x, y, width / 3 - 6, 32}, t("traffic.refuel")))
              act([&] {
                w.refuelVehicle(
                    selected, v.id, shop,
                    std::min(5.f, (v.kind == VehicleKind::Scooter ? 8.f : 40.f) - v.fuel));
              });
            if (ui.button("repairVehicle" + id, {x + width / 3, y, width / 3 - 6, 32},
                          t("traffic.repair")))
              act([&] { w.requestVehicleJob(selected, v.id, shop, false); });
            if (ui.button("towVehicle" + id, {x + width * 2 / 3, y, width / 3 - 6, 32},
                          t("traffic.tow")))
              act([&] { w.requestVehicleJob(selected, v.id, shop, true); });
            y += 42;
            if (v.kind == VehicleKind::DeliveryVan && !v.towTruck &&
                (w.facilities[shop].owner == r.account || w.facilities[shop].manager == selected)) {
              if (ui.button("convertTowTruck" + id, {x, y, width, 32}, t("traffic.convert")))
                act([&] { w.convertServiceTruck(selected, v.id, shop); });
              y += 40;
            }
          }
          if (r.vehicle == v.id) {
            ui.text(x, y, t("traffic.destination"), 13, hex(0xb8c8c9));
            y += 24;
            ui.input("driveX", {x, y, width / 3 - 6, 32}, driveX, true);
            ui.input("driveZ", {x + width / 3, y, width / 3 - 6, 32}, driveZ, true);
            ui.input("driveFloor", {x + width * 2 / 3, y, width / 3 - 6, 32}, driveFloor, true);
            y += 42;
            if (ui.button("autodrive" + id, {x, y, width / 2 - 6, 32}, t("traffic.autodrive")))
              act([&] {
                w.driveTo(selected,
                          {std::stof(driveX), (std::stoi(driveFloor) - 1) * 3.f, std::stof(driveZ)},
                          true);
                paused = false;
              });
            if (ui.button("cancelDrive" + id, {x + width / 2, y, width / 2 - 6, 32},
                          t("traffic.stop")))
              act([&] { w.cancelDrive(selected); });
            y += 42;
            for (const auto &road : w.roads)
              if (road.active && road.kind == RoadKind::FreightLift &&
                  std::hypot(v.pos.x - road.pos.x, v.pos.z - road.pos.z) < 25) {
                if (ui.button("freightCall" + id + "-" + std::to_string(road.id), {x, y, width, 32},
                              t("traffic.call_lift") + " #" + std::to_string(road.id + 1)))
                  act([&] {
                    int here = int(std::round(v.pos.y / 3));
                    w.requestVehicleLift(selected, road.id,
                                         here == road.from ? road.to : road.from);
                    paused = false;
                  });
                y += 40;
              }
          }
        }
      }
    for (const auto &j : w.vehicleJobs)
      if (j.customer == selected || j.worker == selected ||
          (j.worker == none && j.workshop == r.jobSite &&
           r.role == (j.tow ? Role::TowDriver : Role::Repairer) &&
           j.state != VehicleJobState::Complete && j.state != VehicleJobState::Cancelled)) {
        static const char *jobKeys[] = {"traffic.job0", "traffic.job1", "traffic.job2",
                                        "traffic.job3", "traffic.job4", "traffic.job5"};
        y = ui.wrap(x, y, width,
                    t(j.tow ? "traffic.tow" : "traffic.repair") + " #" + std::to_string(j.id + 1) +
                        " · " + t(jobKeys[int(j.state)]),
                    14, hex(0xd6ba7f)) +
            12;
        if (j.state != VehicleJobState::Complete && j.state != VehicleJobState::Cancelled) {
          if (j.customer == selected && ui.button("cancelVehicleJob" + std::to_string(j.id),
                                                  {x, y, width, 32}, t("traffic.cancel_job")))
            act([&] { w.cancelVehicleJob(selected, j.id); });
          y += 40;
          if (j.worker == none && ui.button("takeVehicleJob" + std::to_string(j.id),
                                            {x, y, width, 32}, t("action.accept")))
            act([&] { w.assignVehicleJob(selected, j.id); });
          y += 40;
          if (j.worker == selected && ui.button("attendVehicleJob" + std::to_string(j.id),
                                                {x, y, width, 32}, t("build.start")))
            act([&] {
              w.vehicleWorkDecision(selected);
              paused = false;
            });
          y += 40;
        }
      }
    for (const auto &f : w.facilities)
      if (f.kind == FacilityKind::Workshop && (f.owner == r.account || f.manager == selected)) {
        ui.text(x, y, t("traffic.pump_stock") + " " + std::to_string(int(f.fuelStock)) + " L", 14,
                hex(0xa5cbb9));
        y += 28;
        if (ui.button("stockFuel" + std::to_string(f.id), {x, y, width, 32},
                      t("traffic.import_fuel")))
          act([&] { w.stockFuel(selected, f.id, 100); });
        y += 40;
      }
    y += 16;
    ui.text(x, y, t("parking.title"), 24, hex(0xa5cbb9));
    y += 42;
    for (auto &bay : w.parking) {
      bool ours = bay.vehicle != none && w.vehicles[bay.vehicle].owner == r.account;
      ui.fill({x, y, width, 110}, hex(0x202730), 8);
      ui.text(x + 16, y + 12,
              t("parking.bay") + " #" + std::to_string(bay.id + 1) + " · " + money(bay.dailyPrice) +
                  " / " + t("parking.day"),
              18, hex(0xe0e5df));
      ui.text(x + 16, y + 44,
              t(bay.vehicle == none ? "parking.available"
                : ours              ? "parking.yours"
                                    : "parking.occupied"),
              14, hex(ours ? 0xa5cbb9 : 0x98b0b4));
      if (bay.vehicle == none) {
        Id candidate = none;
        for (auto &v : w.vehicles)
          if (v.owner == r.account && v.bay == none) {
            candidate = v.id;
            break;
          }
        if (candidate != none && ui.button("reserveBay" + std::to_string(bay.id),
                                           {x + 16, y + 73, 220, 27}, t("parking.reserve"), true))
          act([&] { w.reserveParking(selected, candidate, bay.id); });
      } else if (ours) {
        if (ui.button("parkBay" + std::to_string(bay.id), {x + 16, y + 73, 220, 27},
                      t("parking.park")))
          act([&] { w.parkVehicle(selected, bay.vehicle, bay.id); });
        if (ui.button("releaseBay" + std::to_string(bay.id), {x + 250, y + 73, 220, 27},
                      t("parking.release")))
          act([&] { w.releaseParking(selected, bay.vehicle); });
      }
      y += 122;
    }
  }
  void customizationPanel(float x, float y, float width) {
    auto &w = *world;
    auto &r = w.residents[selected];
    ui.text(x, y, t("custom.title"), 27, hex(0xe4e7de));
    y += 40;
    y = ui.wrap(x, y, width, t("custom.desc"), 14, hex(0x9fb3b5)) + 20;
    for (int i = 0; i < 3; ++i)
      if (ui.button("customCategory" + std::to_string(i),
                    {x + i * width / 3, y, width / 3 - 10, 36},
                    t(i == 0   ? "custom.home"
                      : i == 1 ? "custom.clothes"
                               : "custom.vehicle"),
                    customCategory == i))
        customCategory = i;
    y += 60;
    auto swatches = [&](const std::string &key, int value, auto change) {
      ui.text(x, y, t(key), 15, hex(0xc4d1ca));
      float px = x + std::min(230.f, width * .34f);
      for (int c = 0; c < 8; ++c) {
        if (ui.button(key + std::to_string(c), {px + c * 39, y - 6, 33, 33}, "", c == value))
          act([&] { change(c); });
        ui.fill({px + c * 39 + 6, y, 21, 21}, palette(c), 3);
        if (c == value) {
          ui.line(px + c * 39 + 11, y + 10, px + c * 39 + 15, y + 15, hex(0xffffff));
          ui.line(px + c * 39 + 15, y + 15, px + c * 39 + 23, y + 6, hex(0xffffff));
        }
      }
      y += 53;
    };
    if (customCategory == 0) {
      Id h = w.residentHomes[selected];
      if (h == none) {
        ui.text(x, y, t("housing.title"), 18, hex(0xc0b09a));
        return;
      }
      auto &unit = w.housing[h];
      swatches("custom.linen", unit.decor.linen, [&](int c) {
        auto d = unit.decor;
        d.linen = c;
        w.customizeHome(selected, h, d);
      });
      swatches("custom.blanket", unit.decor.blanket, [&](int c) {
        auto d = unit.decor;
        d.blanket = c;
        w.customizeHome(selected, h, d);
      });
      if (unit.owner == r.account) {
        swatches("custom.frame", unit.decor.frame, [&](int c) {
          auto d = unit.decor;
          d.frame = c;
          w.customizeHome(selected, h, d);
        });
        swatches("custom.closet", unit.decor.closet, [&](int c) {
          auto d = unit.decor;
          d.closet = c;
          w.customizeHome(selected, h, d);
        });
      } else {
        y = ui.wrap(x, y, width, t("custom.tenant"), 14, hex(0xd4ae7a)) + 24;
      }
      if (ui.button("curtain", {x, y, 250, 35}, t("custom.curtain"), unit.decor.curtain))
        act([&] {
          auto d = unit.decor;
          d.curtain = !d.curtain;
          w.customizeHome(selected, h, d);
        });
      if (ui.button("closetDoor", {x + 270, y, 250, 35}, t("custom.door"), unit.decor.closetOpen))
        act([&] {
          auto d = unit.decor;
          d.closetOpen = !d.closetOpen;
          w.customizeHome(selected, h, d);
        });
      y += 55;
      if (ui.button("showHome", {x, y, 300, 38}, t("custom.view"), true)) {
        phone = false;
        currentFloor = unit.floor;
        setFirstPerson(false);
        distance = 24;
        orbit = -.7f;
      }
    } else if (customCategory == 1) {
      Id item = r.outfit;
      if (item == none) {
        ui.text(x, y, t("custom.no_clothes"), 17, hex(0xd4ae7a));
        return;
      }
      auto &garment = w.items[item];
      swatches("custom.fabric", garment.look.primary, [&](int c) {
        auto a = garment.look;
        a.primary = c;
        w.customizeClothes(selected, item, a);
      });
      swatches("custom.trousers", garment.look.secondary, [&](int c) {
        auto a = garment.look;
        a.secondary = c;
        w.customizeClothes(selected, item, a);
      });
      for (int i = 0; i < 3; ++i)
        if (ui.button("cut" + std::to_string(i), {x + i * width / 3, y, width / 3 - 10, 38},
                      t("custom.cut" + std::to_string(i)), garment.look.style == i))
          act([&] {
            auto a = garment.look;
            a.style = i;
            w.customizeClothes(selected, item, a);
          });
      y += 56;
      for (int i = 0; i < 3; ++i)
        if (ui.button("accessory" + std::to_string(i), {x + i * width / 3, y, width / 3 - 10, 38},
                      t("custom.accessory" + std::to_string(i)), garment.look.accessory == i))
          act([&] {
            auto a = garment.look;
            a.accessory = i;
            w.customizeClothes(selected, item, a);
          });
      y += 60;
      meter(x, y, width, t("life.hygiene"), garment.cleanliness, hex(0x9bb69b));
    } else {
      Id car = none;
      for (const auto &v : w.vehicles)
        if (v.owner == r.account) {
          car = v.id;
          break;
        }
      if (car == none) {
        ui.wrap(x, y, width, t("custom.no_vehicle"), 18, hex(0xd4ae7a));
        return;
      }
      std::vector<Id> owned;
      for (const auto &v : w.vehicles)
        if (v.owner == r.account)
          owned.push_back(v.id);
      if (std::find(owned.begin(), owned.end(), customVehicle) == owned.end())
        customVehicle = car;
      if (ui.button("nextCustomVehicle", {x + width - 120, y, 120, 30}, "→")) {
        auto i = std::find(owned.begin(), owned.end(), customVehicle) - owned.begin();
        customVehicle = owned[(i + 1) % owned.size()];
      }
      car = customVehicle;
      auto &v = w.vehicles[car];
      ui.text(x, y, t(vehicleKey(v.kind)) + " #" + std::to_string(car + 1), 20, hex(0xa5cbb9));
      y += 40;
      swatches("custom.paint", v.look.primary, [&](int c) {
        auto a = v.look;
        a.primary = c;
        w.customizeVehicle(selected, car, a);
      });
      swatches("custom.trim", v.look.secondary, [&](int c) {
        auto a = v.look;
        a.secondary = c;
        w.customizeVehicle(selected, car, a);
      });
      for (int i = 0; i < 3; ++i)
        if (ui.button("carPart" + std::to_string(i), {x + i * width / 3, y, width / 3 - 10, 38},
                      t("custom.car" + std::to_string(i)), v.look.accessory == i))
          act([&] {
            auto a = v.look;
            a.accessory = i;
            w.customizeVehicle(selected, car, a);
          });
    }
  }
  void medicalPanel(float x, float y, float width) {
    auto &w = *world;
    auto &r = w.residents[selected];
    ui.text(x, y, t("medical.title"), 26, hex(0xe2e8e0));
    y += 42;
    y = ui.wrap(x, y, width, t("medical.desc"), 15, hex(0x9eb2b2)) + 20;
    Id provider = r.medicalProvider == none ? w.nearest(selected, FacilityKind::Infirmary)
                                            : r.medicalProvider;
    if (provider == none) {
      ui.text(x, y, t("medical.no_provider"), 17, hex(0xd7ab78));
      return;
    }
    auto &f = w.facilities[provider];
    ui.text(x, y,
            t("facility.infirmary") + " · " + t("status.floor") + " " +
                std::to_string(f.floor + 1) + " · " + t(w.availability(provider)),
            15, hex(0xa9c7b7));
    y += 34;
    Money prices[] = {40000, 150000, 350000};
    for (int tier = 0; tier < 3; ++tier) {
      ui.fill({x, y, width, 64}, hex(0x202730), 6);
      ui.text(x + 14, y + 11, t("medical.tier" + std::to_string(tier)), 17, hex(0xe1e6db));
      ui.text(x + 14, y + 36, t("medical.features" + std::to_string(tier)), 12, hex(0x9db0b2));
      if (ui.button("medicalPlan" + std::to_string(tier), {x + width - 166, y + 15, 150, 34},
                    money(prices[tier]) + " / 30d",
                    r.medicalTier == tier && r.medicalUntil > w.time))
        act([&] { w.subscribeMedical(selected, provider, tier); });
      y += 74;
    }
    if (r.medicalUntil > w.time) {
      ui.text(x, y,
              t("medical.covered") + " " +
                  std::to_string(int(std::ceil((r.medicalUntil - w.time) / 86400))) + "d",
              14, hex(0x9dc4ab));
      y += 30;
    }
    for (auto &a : w.ambulances)
      if (a.patient == selected && a.state != RescueState::Idle) {
        ui.text(x, y, t("medical.stage" + std::to_string(int(a.state))), 18, hex(0xe1b873));
        y += 32;
      }
    if (ui.button("callAmbulance", {x, y, width, 40}, t("medical.call"), true))
      act([&] {
        w.callAmbulance(selected);
        paused = false;
      });
    y += 52;
    if (r.infectedAt >= 0)
      ui.text(x, y, t("medical.infected"), 16, hex(0xdb9b7e));
  }
  void network() {
    auto &w = *world;
    float left = std::max(24.f, (ui.width - 1000.f) / 2), top = 100,
          width = std::min(1000.f, ui.width - 48.f), height = ui.height - 160.f;
    ui.enabled = true;
    ui.fill({0, 70, float(ui.width), float(ui.height) - 70}, hex(0x071015, .7f));
    ui.fill({left, top, width, height}, hex(0x1a2028), 12);
    ui.fill({left, top, width, 92}, hex(0x22353c), 12);
    ui.text(left + 28, top + 20, "DORMNET", 25, hex(0xe3ba78));
    ui.text(left + 192, top + 27, t("network.tag"), 12, hex(0x9ab0b4));
    if (ui.button("netclose", {left + width - 64, top + 18, 40, 32}, "×")) {
      phone = false;
      return;
    }
    const char *keys[] = {"market", "messages", "orders", "jobs", "vehicles", "style", "medical"};
    for (int i = 0; i < 7; ++i)
      if (ui.button("nettab" + std::to_string(i),
                    {left + 24 + i * (width - 48) / 7, top + 58, (width - 48) / 7 - 7, 30},
                    t(std::string("network.") + keys[i]), false, networkTab == i)) {
        networkTab = i;
        networkScroll = 0;
      }
    float x = left + 28, y = top + 116;
    ui.clip({left + 16, top + 99, width - 32, height - 116});
    if (networkTab == 4 || networkTab == 6 || networkTab == 3 || networkTab == 0 ||
        networkTab == 1) {
      int count = 0;
      for (auto &v : w.vehicles)
        if (v.askingPrice > 0 || v.owner == w.residents[selected].account)
          ++count;
      int saleRows = 0;
      for (auto &i : w.items)
        if ((i.seller != none && i.askingPrice > 0) ||
            (i.owner == w.residents[selected].account && !i.consumed && i.carrier == selected))
          ++saleRows;
      float contentHeight = networkTab == 1   ? messageContentHeight
                            : networkTab == 0 ? 840 + std::min(80, saleRows) * 140
                            : networkTab == 3 ? 760
                            : networkTab == 6 ? 640
                                              : 100 + count * 157 + 58 + w.parking.size() * 122;
      float maximum = std::max(0.f, contentHeight - (height - 116));
      if (ui.hit({left + 16, top + 99, width - 32, height - 116}))
        networkScroll -= float(ui.scroll) * 55;
      networkScroll = std::clamp(networkScroll, 0.f, maximum);
      if (maximum > 0) {
        float track = height - 130, thumb = std::max(32.f, track * (height - 116) / contentHeight);
        ui.fill({left + width - 10, top + 106, 3, track}, hex(0x2e434a), 1);
        ui.fill(
            {left + width - 10, top + 106 + (track - thumb) * networkScroll / maximum, 3, thumb},
            hex(0xa5cbb9), 1);
      }
    }
    Id dealer = w.nearest(selected, FacilityKind::Dealership),
       garage = w.nearest(selected, FacilityKind::Parking);
    bool atDesk =
        networkTab == 4 && ((dealer != none && w.near(selected, w.facilities[dealer].pos, 3)) ||
                            (garage != none && w.near(selected, w.facilities[garage].pos, 3)));
    if (!w.hasDevice(selected) && !atDesk && networkTab != 5) {
      ui.wrap(x, y, width - 56, t("network.offline"), 20, hex(0xd2dfda));
      ui.clip({0, 0, float(ui.width), float(ui.height)});
      return;
    }
    if (networkTab == 6)
      medicalPanel(x, y - networkScroll, width - 56);
    if (networkTab == 5)
      customizationPanel(x, y, width - 56);
    if (networkTab == 4)
      vehiclePanel(x, y - networkScroll, width - 56);
    if (networkTab == 0) {
      y -= networkScroll;
      y = ui.wrap(x, y, width - 56, t("network.desc"), 16, hex(0xa4b7b9)) + 28;
      std::array<ItemKind, 12> products = {
          ItemKind::Food,  ItemKind::Phone,     ItemKind::Laptop,     ItemKind::Medicine,
          ItemKind::Tools, ItemKind::Handgun,   ItemKind::Ammunition, ItemKind::Extinguisher,
          ItemKind::Fan,   ItemKind::Tableware, ItemKind::RiceCooker, ItemKind::Clothes};
      const char *names[] = {"food",  "phone",     "laptop",     "medicine",
                             "tools", "handgun",   "ammunition", "extinguisher",
                             "fan",   "tableware", "ricecooker", "clothes"};
      float card = (width - 80) / 3;
      for (int i = 0; i < int(products.size()); ++i) {
        float cx = x + (i % 3) * (card + 12), cy = y + (i / 3) * 182;
        ui.fill({cx, cy, card, 166}, hex(0x202730), 8);
        ui.fill({cx + 15, cy + 16, 36, 36}, hex(i % 2 ? 0x446168 : 0x645748), 8);
        ui.text(cx + 25, cy + 24, std::to_string(i + 1), 21, hex(0xe6d2b0));
        ui.text(cx + 64, cy + 24, t(std::string("item.") + names[i]), 18, hex(0xe2e6dc));
        ui.wrap(cx + 16, cy + 65, card - 32, t(std::string("item.desc.") + names[i]), 14,
                hex(0x9bb0b3));
        ui.text(cx + 16, cy + 128, money(w.productPrice(products[i])), 20, hex(0xa5cbb9));
        if (ui.button("product" + std::to_string(i), {cx + card - 102, cy + 122, 86, 31},
                      t("action.buy"), true))
          act([&] {
            w.order(selected, w.nearest(selected, FacilityKind::Shop), products[i]);
            networkTab = 2;
            paused = false;
          });
      }
      float productHeight = float((products.size() + 2) / 3) * 182;
      ui.text(x, y + productHeight + 14, t("network.escrow"), 13, hex(0x9ab0b2));
      y += productHeight + 64;
      ui.text(x, y, t("trade.title"), 21, hex(0xa5cbb9));
      y += 35;
      y = ui.wrap(x, y, width - 56, t("trade.desc"), 14, hex(0xa4b7b9)) + 20;
      int rows = 0;
      for (auto &item : w.items)
        if (!item.consumed && item.owner == w.residents[selected].account &&
            item.carrier == selected && item.reservedAt == none &&
            w.residents[selected].outfit != item.id && item.kind != ItemKind::Materials &&
            item.kind != ItemKind::Waste && rows++ < 40) {
          ui.text(x, y, t(itemLabel(item.kind)) + " #" + std::to_string(item.id + 1), 15,
                  hex(0xd1ddd8));
          y += 26;
          Money price = item.kind == ItemKind::Laptop    ? 30000
                        : item.kind == ItemKind::Phone   ? 7000
                        : item.kind == ItemKind::Handgun ? 60000
                                                         : 1000;
          if (ui.button("listItem" + std::to_string(item.id), {x, y, width - 56, 30},
                        item.askingPrice ? t("trade.withdraw")
                                         : t("trade.list") + " · " + money(price)))
            act([&] { w.listItem(selected, item.id, item.askingPrice ? 0 : price); });
          y += 48;
        }
      rows = 0;
      for (auto &item : w.items)
        if (!item.consumed && item.seller != none && item.seller != selected &&
            item.askingPrice > 0 && rows++ < 40) {
          y = ui.wrap(x, y, width - 56,
                      t(itemLabel(item.kind)) + " · " + money(item.askingPrice) + " · " +
                          w.displayName(item.seller, locale.language),
                      15, hex(0xd1ddd8)) +
              8;
          if (ui.button("meetSeller" + std::to_string(item.id), {x, y, (width - 64) / 2, 30},
                        t("info.meeting")))
            act([&] {
              auto report = w.requestTradeMeeting(selected, item.id);
              w.followInformation(selected, report);
              paused = false;
            });
          if (ui.button("buyUsed" + std::to_string(item.id),
                        {x + (width - 64) / 2 + 8, y, (width - 64) / 2, 30}, t("trade.handover")))
            act([&] { w.buyItem(selected, item.id); });
          y += 40;
          if (ui.button("saveOffer" + std::to_string(item.id), {x, y, width - 56, 30},
                        t("info.save_offer")))
            act([&] { w.observeInformation(selected, InformationKind::Trade, item.id); });
          y += 48;
        }
    }
    if (networkTab == 1) {
      if (w.residents[selected].activity == Activity::Sleeping) {
        ui.wrap(x, y, width - 56, t("info.error.asleep"), 16, hex(0xa9bdbe));
        ui.clip({0, 0, float(ui.width), float(ui.height)});
        return;
      }
      w.readMessages(selected);
      float begin = y;
      y -= networkScroll;
      ui.text(x, y, t("network.recipient"), 14, hex(0xa0b4b7));
      ui.input("recipient", {x, y + 27, 160, 37}, recipient, true);
      ui.input("msg", {x + 178, y + 27, width - 354, 37}, message);
      if (ui.button("send", {x + width - 156, y + 27, 100, 37}, t("action.send"), true))
        act([&] {
          w.sendMessage(selected, informationRecipient(), message);
          message.clear();
          messagePage = 0;
          networkScroll = 0;
        });
      y += 100;
      if (messageViewer != selected) {
        messageViewer = selected;
        messageContact = none;
        messagePage = 0;
        messageCacheActor = none;
      }
      if (messageCacheActor != selected || messageCacheContact != messageContact ||
          messageCacheCount != w.messages.size()) {
        messageRows = w.messageHistory(selected, messageContact);
        messageCacheActor = selected;
        messageCacheContact = messageContact;
        messageCacheCount = w.messages.size();
      }
      if (messageContact != none) {
        y = ui.wrap(x, y, width - 56,
                    t("history.conversation") + " · " +
                        w.displayName(messageContact, locale.language),
                    14, hex(0xa5cbb9)) +
            10;
        if (ui.button("allMessageContacts", {x, y, width - 56, 29}, t("history.all_messages"))) {
          messageContact = none;
          messageCacheActor = none;
          messagePage = 0;
          networkScroll = 0;
        }
        y += 39;
      }
      int maximum = std::max(0, (int(messageRows.size()) - 1) / 8);
      messagePage = std::clamp(messagePage, 0, maximum);
      if (ui.button("messagePrev", {x, y, 62, 29}, "←") && messagePage > 0) {
        --messagePage;
        networkScroll = 0;
      }
      ui.text(x + 80, y + 7,
              t("history.page") + " " + std::to_string(messagePage + 1) + " / " +
                  std::to_string(maximum + 1),
              13, hex(0x9bb0b3));
      if (ui.button("messageNext", {x + width - 118, y, 62, 29}, "→") && messagePage < maximum) {
        ++messagePage;
        networkScroll = 0;
      }
      y += 43;
      for (int n = messagePage * 8; n < std::min(int(messageRows.size()), messagePage * 8 + 8);
           ++n) {
        std::size_t index = messageRows[n];
        const auto &entry = w.messages[index];
        y = ui.wrap(x, y, width - 56,
                    timeLabel(entry.time) + " · " + w.displayName(entry.from, locale.language) +
                        " → " + w.displayName(entry.to, locale.language),
                    13, hex(0xa5cbb9)) +
            10;
        y = ui.wrap(x, y, width - 56,
                    entry.hasInformation ? informationDescription(entry.information) : entry.text,
                    15, hex(0xe0e5de)) +
            10;
        if (entry.hasInformation) {
          y = ui.wrap(x, y, width - 56, informationProvenance(entry.information, entry.read), 12,
                      hex(0x9bb0b3)) +
              8;
          y = ui.wrap(x, y, width - 56,
                      t(entry.read ? "info.read" : "info.pending") + " · " +
                          t(w.informationStale(entry.information) ? "info.stale" : "info.fresh"),
                      12, hex(0xc1cbb7)) +
              10;
          if (entry.to == selected && entry.read) {
            if (ui.button("recallMessage" + std::to_string(index), {x, y, width - 56, 30},
                          t("history.recall")))
              act([&] {
                notify(
                    t(w.recallMessage(selected, index) ? "history.recalled" : "history.current"));
              });
            y += 40;
          }
        }
        ui.line(x, y, x + width - 56, y, hex(0x34464b));
        y += 20;
      }
      if (messageRows.empty())
        y = ui.wrap(x, y, width - 56, t("network.no_messages"), 16, hex(0x91aaaf)) + 20;
      messageContentHeight = std::max(220.f, y + networkScroll - begin + 24);
    }
    if (networkTab == 2) {
      const char *state[] = {"waiting", "pickup", "delivering", "delivered", "cancelled", "lost"};
      int n = 0;
      for (auto it = w.orders.rbegin(); it != w.orders.rend() && n < 8; ++it)
        if (it->buyer == selected) {
          auto &o = *it;
          ui.fill({x, y, width - 56, 86}, hex(0x202730), 8);
          ui.text(x + 16, y + 13,
                  "#" + std::to_string(o.id + 1) + " · " +
                      t(std::string("order.") + state[int(o.state)]),
                  19, hex(0xe2e6de));
          ui.text(x + 16, y + 48,
                  o.courier == none ? t("order.waiting")
                                    : w.displayName(o.courier, locale.language),
                  14, hex(0x9db1b5));
          ui.text(x + width - 205, y + 34, money(o.price + o.deliveryFee), 22, hex(0xa5cbb9));
          y += 100;
          ++n;
        }
      if (!n)
        ui.text(x, y, t("network.no_orders"), 18, hex(0x93abad));
    }
    if (networkTab == 3) {
      y -= networkScroll;
      auto &r = w.residents[selected];
      if (video == none || std::size_t(video) >= w.videos.size() ||
          w.videos[video].worker != selected)
        for (const auto &v : w.videos)
          if (v.worker == selected && !v.submitted) {
            video = v.id;
            break;
          }
      bool legacyVideo = video != none && std::size_t(video) < w.videos.size() &&
                         w.videos[video].worker == selected && !w.videos[video].submitted;
      if ((r.role == Role::Programmer || r.role == Role::Administrator ||
           r.role == Role::VideoEditor) &&
          !legacyVideo) {
        ui.text(x, y, t("office.title"), 25, hex(0xe0e7dc));
        y += 38;
        if (office == none || std::size_t(office) >= w.officeOrders.size() ||
            w.officeOrders[office].worker != selected) {
          y = ui.wrap(x, y, width - 56, t("office.contract_desc"), 16, hex(0xa4bab9)) + 25;
          if (ui.button("officeContract", {x, y, width - 56, 40}, t("office.start"), true))
            act([&] {
              office = w.officeOrder(selected);
              program.clear();
              assignments = {-1, -1, -1, -1};
              paused = false;
            });
        } else {
          auto &o = w.officeOrders[office];
          auto requestLabel = [&](int slot) {
            Id target = o.tickets[slot];
            if (target == none)
              return t("office.no_request");
            int type = (slot + o.brief) % 4;
            std::string subject =
                (type == 0 || type == 3) ? t(facilityKey(w.facilities[target].kind))
                : type != 2 && w.incidents[target].suspect == none
                    ? t("security.unknown")
                    : w.displayName(type == 2 ? target : w.incidents[target].suspect,
                                    locale.language);
            return t("office.ticket" + std::to_string(type)) + " · " + subject + " #" +
                   std::to_string(target + 1);
          };
          if (o.submitted) {
            ui.text(x, y, t("office.score") + " " + std::to_string(int(o.quality)) + " / 100", 22,
                    hex(0xb8ce9d));
            y += 45;
            if (o.liveRequests)
              for (int slot = 0; slot < 4; ++slot)
                if (o.tickets[slot] != none) {
                  y = ui.wrap(x, y, width - 56, requestLabel(slot), 15, hex(0xc8d7d0)) + 8;
                  y = ui.wrap(x, y, width - 56,
                              t("office.result" + std::to_string(o.outcomes[slot])), 13,
                              o.outcomes[slot] >= 3 ? hex(0xd8a77c) : hex(0xa8c9b2)) +
                      20;
                }
            if (ui.button("nextContract", {x, y, 320, 38}, t("office.next")))
              office = none;
          } else {
            y = ui.wrap(x, y, width - 56,
                        t(o.role == Role::Programmer ? "office.brief" + std::to_string(o.brief)
                          : o.role == Role::VideoEditor
                              ? "office.video_brief" + std::to_string(o.brief)
                              : "office.admin_brief"),
                        16, hex(0xb9c8bf)) +
                18;
            ui.text(x, y,
                    t("office.attendance") + " " +
                        std::to_string(int((o.total - o.remaining) / 60)) + " min · " +
                        money(o.budget),
                    13, hex(0xd2b57f));
            y += 32;
            if (o.role == Role::Programmer) {
              for (int op = 0; op < 7; ++op) {
                if (ui.button("codeOp" + std::to_string(op),
                              {x + (op % 4) * (width - 56) / 4, y + (op / 4) * 42,
                               (width - 56) / 4 - 8, 34},
                              t("office.op" + std::to_string(op))) &&
                    program.size() < 8)
                  program.push_back(op);
              }
              y += 94;
              ui.text(x, y, t("office.pipeline"), 13, hex(0x99b4b6));
              y += 26;
              std::string pipeline;
              for (int op : program) {
                if (!pipeline.empty())
                  pipeline += " → ";
                pipeline += t("office.op" + std::to_string(op));
              }
              y = ui.wrap(x, y, width - 56, pipeline.empty() ? t("office.empty") : pipeline, 17,
                          hex(0xe3d3b0)) +
                  18;
              if (ui.button("codeUndo", {x, y, 110, 32}, t("office.undo")) && !program.empty())
                program.pop_back();
              y += 46;
              auto result = w.runProgram({-2, 1, 3, 0, 5}, program);
              std::string values;
              for (int n : result) {
                if (!values.empty())
                  values += ", ";
                values += std::to_string(n);
              }
              ui.text(x, y, "[-2, 1, 3, 0, 5] → [" + values + "]", 17, hex(0xaac8b3));
              y += 35;
            } else if (o.role == Role::VideoEditor) {
              for (std::size_t i = 0; i < clips.size(); ++i) {
                ui.fill({x, y, width - 240, 42}, hex(0x202730), 6);
                ui.text(x + 15, y + 12, t("clip." + std::to_string(clips[i])), 16, hex(0xdce4db));
                if (ui.button("clipUp" + std::to_string(i), {x + width - 218, y, 54, 42}, "↑") &&
                    i > 0)
                  std::swap(clips[i], clips[i - 1]);
                if (ui.button("clipDown" + std::to_string(i), {x + width - 154, y, 54, 42}, "↓") &&
                    i + 1 < clips.size())
                  std::swap(clips[i], clips[i + 1]);
                y += 50;
              }
            } else {
              for (int ticket = 0; ticket < 4; ++ticket) {
                int type = (ticket + o.brief) % 4;
                if (o.liveRequests && o.tickets[ticket] == none)
                  continue;
                y = ui.wrap(x, y, width - 56,
                            o.liveRequests ? requestLabel(ticket)
                                           : t("office.ticket" + std::to_string(type)),
                            16, hex(0xd0d9d1)) +
                    10;
                for (int dept = 0; dept < 4; ++dept)
                  if (ui.button("routeTicket" + std::to_string(ticket) + "_" + std::to_string(dept),
                                {x + dept * (width - 56) / 4, y, (width - 56) / 4 - 8, 30},
                                t("office.dept" + std::to_string(dept)),
                                assignments[ticket] == dept))
                    assignments[ticket] = dept;
                y += 42;
              }
            }
            const auto &answer = o.role == Role::Programmer    ? program
                                 : o.role == Role::VideoEditor ? clips
                                                               : assignments;
            ui.text(x, y,
                    t("office.tests") + " " + std::to_string(int(w.scoreOffice(office, answer))) +
                        " / 100",
                    18, hex(0xe2b56c));
            y += 35;
            bool ready = o.total - o.remaining >= 600 && w.operational(o.facility) &&
                         w.near(selected, w.facilities[o.facility].pos, 3) && w.hasDevice(selected);
            bool enabled = ui.enabled;
            ui.enabled = enabled && ready;
            if (ui.button("submitOffice", {x, y, width - 56, 40},
                          t(ready ? "work.submit" : "office.work_required"), ready))
              act([&] { w.submitOffice(office, answer); });
            ui.enabled = enabled;
          }
        }
      } else if (r.role != Role::VideoEditor) {
        ui.wrap(x, y, width - 56, t("work.desc"), 20, hex(0xb2c1c0));
        if (ui.button("netToJobs", {x, y + 70, 260, 40}, t("nav.work"), true)) {
          phone = false;
          tab = 2;
          scrollOffset = 0;
        }
      } else {
        ui.text(x, y, t("work.timeline"), 13, hex(0xa5cbb9));
        y += 30;
        y = ui.wrap(x, y, width - 56, t("work.brief"), 16, hex(0xb2c1c0)) + 20;
        if (video == none || std::size_t(video) >= w.videos.size() ||
            w.videos[video].worker != selected) {
          if (ui.button("commission", {x, y, 330, 42}, t("work.commission"), true))
            act([&] { video = w.commissionVideo(selected, w.dormAccount, r.employer, 24000); });
        } else if (w.videos[video].submitted) {
          ui.text(x, y, t("work.submitted"), 20, hex(0xa7c4ac));
        } else {
          for (std::size_t i = 0; i < clips.size(); ++i) {
            ui.fill({x, y, width - 240, 42}, hex(i % 2 ? 0x243a40 : 0x203239), 6);
            ui.text(x + 15, y + 12, t("clip." + std::to_string(clips[i])), 16, hex(0xdce4db));
            if (ui.button("up" + std::to_string(i), {x + width - 218, y, 54, 42}, "↑") && i > 0)
              std::swap(clips[i], clips[i - 1]);
            if (ui.button("down" + std::to_string(i), {x + width - 154, y, 54, 42}, "↓") &&
                i + 1 < clips.size())
              std::swap(clips[i], clips[i + 1]);
            y += 50;
          }
          ui.text(x, y + 12,
                  t("work.preview") + " · " + std::to_string(int(w.scoreVideo(clips))) + " / 100",
                  17, hex(0xa5cbb9));
          if (ui.button("submitVideo", {x + width - 314, y, 258, 40}, t("work.submit"), true))
            act([&] { w.submitVideo(video, clips); });
        }
      }
    }
    ui.clip({0, 0, float(ui.width), float(ui.height)});
  }
  void distantFloors() {
    if (!world) {
      if (renderer->instanceCount())
        renderer->setInstances({});
      return;
    }
    if (instanceFloor == currentFloor && instanceRange == visibleFloors &&
        instanceView == firstPerson && instanceCutaway == cutaway && glfwGetTime() < nextInstances)
      return;
    instanceFloor = currentFloor;
    instanceRange = visibleFloors;
    instanceView = firstPerson;
    instanceCutaway = cutaway;
    nextInstances = glfwGetTime() + 1;
    int range = renderer->software ? std::min(visibleFloors, 24) : visibleFloors;
    int first = std::max(0, currentFloor - range / 3),
        last = std::min(world->config.floors, first + range);
    // Optional cutaway reveals the selected floor; full tower view keeps upper instances.
    if (!firstPerson && cutaway) {
      first = std::max(0, currentFloor - range + 1);
      last = currentFloor + 1;
    }
    int nearFirst = firstPerson ? std::max(0, currentFloor - 2) : currentFloor;
    int nearLast = currentFloor + (firstPerson ? 5 : 1);
    std::vector<Instance> instances;
    instances.reserve(std::size_t(range) * 400);
    auto add = [&](Vec3 p, Vec3 size, Color color, float yaw = 0) {
      instances.push_back({p, yaw, size, 0, color});
    };
    for (int floor = first; floor < last; ++floor) {
      if (floor >= nearFirst && floor < nearLast)
        continue;
      auto l = world->layout(floor);
      float y = floor * 3.f, hw = l.halfWidth(), hd = l.halfDepth(), sw = l.shaftWidth();
      Color slab = hex(0x39494e), steel = hex(0x63757c);
      if (!l.deck) {
        for (int side : {-1, 1})
          for (int end : {-1, 1})
            add({side * (hw - .2f), y + 1.5f, end * (hd - .2f)}, {.4f, 3, .4f}, steel);
        for (int i = 0; i < l.ladderCount(); ++i) {
          auto p = l.ladder(i, y);
          for (float dx : {-.48f, .48f})
            add(p + Vec3{dx, 1.5f, 0}, {.08f, 3, .08f}, steel);
          for (float h = .25f; h < 3; h += .3f)
            add(p + Vec3{0, h, 0}, {1, .05f, .05f}, steel);
        }
        continue;
      }
      for (const auto &wall : world->interiorWalls)
        if (wall.active && wall.floor == floor)
          for (const auto &part : world->wallSegments(wall))
            add((part.min + part.max) * .5f, obstacleHalf(part) * 2, integrityColor(wall.integrity),
                part.yaw);
      for (const auto &piece : l.slabs(floor))
        add(piece.center, piece.size, slab);
      for (int side : {-1, 1})
        for (auto [start, end] : l.shaftRailSpans(side))
          for (float h : {.6f, 1.f})
            add({side * (sw + .05f), y + h, (start + end) * .5f}, {.06f, .06f, end - start},
                steel);
      for (int a : {-1, 1})
        for (int b : {-1, 1})
          add({a * (hw - .2f), y + 1.5f, b * (hd - .2f)}, {.4f, 3, .4f}, steel);
      for (int i = 0; i < l.ladderCount(); ++i) {
        auto p = l.ladder(i, y);
        for (float dx : {-.48f, .48f})
          add(p + Vec3{dx, 1.5f, 0}, {.08f, 3, .08f}, hex(0xc9a45e));
        for (float step = .25f; step < 3; step += .3f)
          add(p + Vec3{0, step, 0}, {1, .05f, .05f}, steel);
      }
      auto found = world->floorHomes.find(floor);
      if (found != world->floorHomes.end())
        for (Id id : found->second) {
          const auto &home = world->housing[id];
          if (!home.active)
            continue;
          Vec3 p = world->homePosition(id);
          float tier = home.custom ? 0 : float(home.bed / l.tierSize());
          add(p + Vec3{0, .48f + tier * 1.25f, 0}, {1.05f, .14f, 2.45f}, palette(home.decor.linen));
          if (tier == 0)
            for (int side : {-1, 1})
              add(p + Vec3{side * .57f, 1.4f, 1.23f}, {.07f, 2.8f, .07f}, steel);
        }
      auto facilities = world->floorFacilities.find(floor);
      if (facilities != world->floorFacilities.end())
        for (Id id : facilities->second) {
          const auto &f = world->facilities[id];
          if (!f.demolished && f.kind != FacilityKind::Ramp && f.kind != FacilityKind::FreightLift)
            add(f.pos + Vec3{0, .6f, 0}, {1.9f, 1.2f, 1.3f}, hex(0x8c9488));
        }
    }
    renderer->setInstances(std::move(instances));
  }
  void buildScene(std::vector<Vertex> &v, float realTime) {
    auto ceilingLight = [&](Vec3 p, Color color) {
      std::size_t start = v.size();
      box(v, p, {2.1f, .06f, .18f}, color);
      for (std::size_t i = start; i < v.size(); ++i)
        v[i].material.x = -2;
    };
    float floorY = currentFloor * 3.f;
    float ceilingCut = !firstPerson && cutaway ? (currentFloor + 1) * 3.f : 1e9f;
    int first = firstPerson ? std::max(0, currentFloor - 2) : currentFloor;
    int last = world ? std::min(world->config.floors, currentFloor + (firstPerson ? 5 : 1)) : 10;
    std::map<std::pair<int, int>, const HousingUnit *> visibleHomes;
    if (world)
      for (const auto &h : world->housing)
        if (h.active && !h.custom && h.floor >= first && h.floor < last)
          visibleHomes[{h.floor, h.bed}] = &h;
    auto homeStyle = [&](int floor, int bed) {
      auto it = visibleHomes.find({floor, bed});
      return it == visibleHomes.end() ? HomeStyle{} : it->second->decor;
    };
    Color steel = hex(0x566b73), floor = hex(0x39494e), rail = hex(0x768b91);
    for (int f = first; f < last; ++f) {
      float y = f * 3.f;
      std::size_t slabStart = v.size();
      auto l = world ? world->layout(f) : Layout{};
      float hw = l.halfWidth(), hd = l.halfDepth(), sw = l.shaftWidth(), sd = l.shaftDepth();
      if (!l.deck) {
        for (int side : {-1, 1})
          for (int end : {-1, 1})
            box(v, {side * (hw - .2f), y + 1.5f, end * (hd - .2f)}, {.4f, 3, .4f}, steel);
        for (int i = 0; i < l.ladderCount(); ++i) {
          auto p = l.ladder(i, y);
          for (float dx : {-.48f, .48f})
            box(v, p + Vec3{dx, 1.5f, 0}, {.08f, 3, .08f}, steel);
          for (float h = .25f; h < 3; h += .3f)
            box(v, p + Vec3{0, h, 0}, {1, .05f, .05f}, steel);
        }
        continue;
      }
      const auto slabs = l.slabs(f);
      for (const auto &piece : slabs)
        box(v, piece.center, piece.size, floor);
      for (std::size_t i = slabStart; i < v.size(); ++i) {
        auto &vertex = v[i];
        vertex.material = assets.meshes.at("concrete_floor_02").vertices.front().material;
        vertex.u = vertex.p.x * .08f;
        vertex.v = vertex.p.z * .08f;
        // Use the same texture-tint blend as recolorable surfaces to keep worn concrete
        // readable without amplifying its high-contrast aggregate across huge slabs.
        vertex.color = {.43f, .48f, .50f, .82f};
        vertex.normalScale = -1;
      }
      if (world)
        for (const auto &[section, integrity] : world->floorPlans[f].slabIntegrity) {
          if (integrity == 0)
            continue;
          auto bounds = slabSection(section.first, section.second);
          for (const auto &piece : slabs) {
            Vec3 low = piece.center - piece.size * .5f, high = piece.center + piece.size * .5f;
            float x0 = std::max(low.x, bounds.x0), x1 = std::min(high.x, bounds.x1);
            float z0 = std::max(low.z, bounds.z0), z1 = std::min(high.z, bounds.z1);
            if (x1 - x0 > .01f && z1 - z0 > .01f) {
              Color tint = integrityColor(integrity);
              box(v, {(x0 + x1) * .5f, y + .005f, (z0 + z1) * .5f},
                  {x1 - x0, .01f, z1 - z0}, tint);
            }
          }
        }
      if (world)
        for (const auto &wall : world->interiorWalls)
          if (wall.active && wall.floor == f)
            for (const auto &part : world->wallSegments(wall))
              orientedBox(v, (part.min + part.max) * .5f, obstacleHalf(part) * 2,
                          integrityColor(wall.integrity), part.yaw);
      for (int side : {-1, 1}) {
        bool liftGate =
            world && side == 1 &&
            std::any_of(world->lifts.begin(), world->lifts.end(), [&](const LiftCar &car) {
              auto &stops = world->facilities[car.facility].stops;
              return std::find(stops.begin(), stops.end(), f) != stops.end();
            });
        float edge = side * (l.shaftWidth() + .05f);
        for (auto [start, end] : l.shaftRailSpans(side, liftGate)) {
          for (float z = start; z <= end; z += 4)
            cylinder(v, {edge, y, z}, {edge, y + 1, z}, .045f, rail, 5);
          for (float height : {.5f, 1.f})
            cylinder(v, {edge, y + height, start}, {edge, y + height, end}, .04f, rail, 6);
        }
        if (liftGate) {
          box(v, {l.shaftWidth() + .05f, y + 1.6f, 1.5f}, {.16f, 3.2f, .16f}, hex(0xb08f56));
          box(v, {l.shaftWidth() + .05f, y + 1.6f, -1.5f}, {.16f, 3.2f, .16f}, hex(0xb08f56));
        }
        if (l.residential(f, world ? world->config.floors : 2000))
          for (int row = 0; row < l.banks() / 2; ++row)
            for (int k = 0; k < l.cells(); ++k) {
              int base = k * l.banks() + (side < 0 ? 0 : l.banks() / 2) + row;
              if (world && !visibleHomes.contains({f, base}) &&
                  !visibleHomes.contains({f, base + l.tierSize()}))
                continue;
              auto bp = l.bed(f, base);
              float x = bp.x, z = bp.z;
              if (firstPerson && world &&
                  length(Vec3{x, world->position(selected).y, z} - world->position(selected)) > 65)
                continue;
              Color linen = hex((k + row + f) % 3 == 0 ? 0x97a7aa
                                : (k + f) % 3 == 1     ? 0x798c95
                                                       : 0xb9b6a8);
              for (int level = 0; level < 2; ++level) {
                if (world && !visibleHomes.contains({f, level * l.tierSize() + base}))
                  continue;
                auto decor = homeStyle(f, level * l.tierSize() + base);
                linen = palette(decor.linen);
                Color frame = palette(decor.frame);
                float by = y + .48f + level * 1.25f;
                box(v, {x, by, z}, {1.05f, .14f, 2.45f}, linen);
                box(v, {x, by + .12f, z - .86f}, {.85f, .15f, .52f}, hex(0xd4d5c8));
                box(v, {x, by + .13f, z + .45f}, {1.0f, .12f, 1.1f}, palette(decor.blanket));
                float curtainOpen = float(decor.curtain);
                if (world) {
                  Id homeId = Id(visibleHomes.at({f, level * l.tierSize() + base}) -
                                 &world->housing.front());
                  auto [curtain, inserted] = curtainAnimation.try_emplace(homeId, curtainOpen);
                  curtain->second +=
                      (curtainOpen - curtain->second) * (1 - std::exp(-sceneDelta * 8));
                  curtainOpen = curtain->second;
                }
                if (curtainOpen > .01f) {
                  float span = .18f + 2.17f * curtainOpen;
                  for (int fold = 0; fold < 8; ++fold)
                    box(v,
                        {x + .62f + std::sin(fold * 1.5708f) * .025f, by + .52f,
                         z - 1.17f + span * (fold + .5f) / 8},
                        {.018f, .8f, span / 8 + .004f}, palette(decor.blanket));
                }
                cylinder(v, {x - .56f, by + .28f, z - 1.2f}, {x - .56f, by + .28f, z + 1.2f}, .033f,
                         frame, 5);
                cylinder(v, {x + .56f, by + .28f, z - 1.2f}, {x + .56f, by + .28f, z + 1.2f}, .033f,
                         frame, 5);
              }
              for (int a : {-1, 1})
                for (int b : {-1, 1})
                  cylinder(v, {x + a * .57f, y, z + b * 1.23f},
                           {x + a * .57f, y + 2.8f, z + b * 1.23f}, .045f, steel, 5);
              if ((k + f) % 3 == 0) {
                box(v, {x + 1.2f, y + .55f, z + .4f}, {.52f, 1.1f, .65f}, hex(0x52646b));
                box(v, {x + 1.2f, y + 1.16f, z + .4f}, {.5f, .1f, .6f}, hex(0xc0b5a1));
              }
              if (k % 4 == 1)
                box(v, {x, y + 2.35f, z + 1.26f}, {1.2f, .7f, .035f}, hex(0x51585e));
            }
      }
      for (float x = -84; x <= 84; x += 12)
        for (float z = -48; z <= 48; z += 12)
          if (std::abs(x) < hw && std::abs(z) < hd && l.supported({x, y, z}))
            ceilingLight({x, y + 2.86f, z}, hex(0xd7e7ec));
      if (!world || f + 1 < world->config.floors)
        for (int i = 0; i < l.ladderCount(); ++i) {
          auto p = l.ladder(i, y);
          for (float dx : {-.48f, .48f})
            cylinder(v, p + Vec3{dx, 0, 0}, p + Vec3{dx, 3, 0}, .055f, hex(0xc9a45e), 6);
          for (float sy = .25f; sy < 3; sy += .28f)
            cylinder(v, p + Vec3{-.48f, sy, 0}, p + Vec3{.48f, sy, 0}, .04f, rail, 6);
          auto landing = l.landing(i, y);
          box(v, landing + Vec3{0, .015f, 0}, {1.15f, .025f, 1.2f}, hex(0xb58f4d));
        }
    }
    for (int side : {-1, 1})
      for (int front : {-1, 1})
        box(v,
            {side * (world ? world->layout(currentFloor).halfWidth() - .2f : 255.8f),
             (first + last) * 1.5f,
             front * (world ? world->layout(currentFloor).halfDepth() - .2f : 255.8f)},
            {.4f, (last - first) * 3.f, .4f}, steel);
    if (!world)
      return;
    auto &w = *world;
    for (auto &f : w.facilities)
      if (!f.demolished && f.floor >= first && f.floor < last && f.kind != FacilityKind::Ramp &&
          f.kind != FacilityKind::FreightLift) {
        Color c = hex(f.kind == FacilityKind::Food        ? 0x9f8255
                      : f.kind == FacilityKind::Water     ? 0x557d8c
                      : f.kind == FacilityKind::Infirmary ? 0x859e8c
                                                          : 0x686f76);
        box(v, f.pos + Vec3{0, .55f, 0}, {1.8f, 1.1f, 1.2f}, c);
        box(v, f.pos + Vec3{0, 1.15f, 0}, {1.9f, .1f, 1.3f}, hex(0xb5b5a8));
        box(v, f.pos + Vec3{0, 2.3f, 0}, {1.9f, .5f, .2f}, c);
        for (int station = 0; station < std::min(16, f.stations); ++station) {
          Vec3 p = w.servicePosition(f.id, station);
          Color ceramic = hex(0xc9ccc1), dark = hex(0x293d44);
          if (f.kind == FacilityKind::Toilet) {
            box(v, p + Vec3{0, .23f, 0}, {.4f, .46f, .6f}, ceramic);
            sphere(v, p + Vec3{0, .48f, -.06f}, {.26f, .10f, .34f}, ceramic, 5, 8);
            box(v, p + Vec3{0, .62f, .25f}, {.48f, .65f, .18f}, ceramic);
            for (int side : {-1, 1})
              box(v, p + Vec3{side * .35f, 1.f, 0}, {.04f, 2, 1.1f}, hex(0x526971));
          } else if (f.kind == FacilityKind::Shower) {
            box(v, p + Vec3{0, .03f, 0}, {.67f, .06f, .74f}, ceramic);
            cylinder(v, p + Vec3{0, .2f, .3f}, p + Vec3{0, 2.2f, .3f}, .028f, rail, 5);
            box(v, p + Vec3{0, 2.18f, 0}, {.28f, .04f, .32f}, rail);
            bool active = std::any_of(f.serving.begin(), f.serving.end(),
                                      [&](const Service &a) { return a.station == station; });
            if (active)
              for (int drop = 0; drop < 7; ++drop) {
                float y = 2.1f - std::fmod(realTime * 1.8f + drop * .27f, 1.9f);
                cylinder(v, p + Vec3{(drop % 3 - 1) * .1f, y, 0},
                         p + Vec3{(drop % 3 - 1) * .1f, y - .15f, 0}, .007f, hex(0x9cc7cf), 4);
              }
          } else if (f.kind == FacilityKind::Washbasin) {
            Vec3 basin = p + Vec3{0, 0, -.65f};
            box(v, basin + Vec3{0, .42f, 0}, {.64f, .84f, .5f}, dark);
            box(v, basin + Vec3{0, .85f, 0}, {.65f, .08f, .53f}, ceramic);
            box(v, basin + Vec3{0, .9f, 0}, {.42f, .025f, .32f}, hex(0x577b88));
            cylinder(v, basin + Vec3{0, .9f, -.22f}, basin + Vec3{0, 1.15f, -.22f}, .022f, rail, 6);
            cylinder(v, basin + Vec3{0, 1.15f, -.22f}, basin + Vec3{0, 1.15f, -.02f}, .022f, rail,
                     6);
            box(v, basin + Vec3{.24f, .97f, .06f}, {.08f, .14f, .1f}, hex(0xb4ccab));
            bool washing =
                std::any_of(f.serving.begin(), f.serving.end(), [&](const Service &service) {
                  return service.station == station && service.until >= 0 && w.operational(f.id) &&
                         length(w.position(service.resident) - p) < .3f;
                });
            if (washing) {
              cylinder(v, basin + Vec3{.1f, .94f, .05f}, basin + Vec3{.1f, .97f, .05f}, .12f,
                       ceramic, 12);
              box(v, basin + Vec3{std::sin(realTime * 3) * .08f, .97f, -.05f}, {.1f, .04f, .07f},
                  hex(0xb7c485));
              cylinder(v, basin + Vec3{0, 1.13f, -.02f}, basin + Vec3{0, .91f, -.02f}, .009f,
                       hex(0x8ac3ce), 5);
              for (int bubble = 0; bubble < 4; ++bubble)
                sphere(v,
                       basin + Vec3{std::sin(realTime * 2 + bubble) * .13f, .93f,
                                    std::cos(realTime * 1.7f + bubble) * .09f},
                       {.025f, .015f, .025f}, hex(0xd8e4df), 3, 5);
            }
          } else if (f.kind == FacilityKind::School) {
            box(v, p + Vec3{0, .72f, -.42f}, {.65f, .055f, .42f}, hex(0x8c8270));
            for (float side : {-.27f, .27f})
              cylinder(v, p + Vec3{side, 0, -.42f}, p + Vec3{side, .7f, -.42f}, .022f, rail, 5);
            box(v, p + Vec3{0, .4f, .1f}, {.38f, .055f, .35f}, hex(0x52636b));
            for (float side : {-.15f, .15f})
              cylinder(v, p + Vec3{side, 0, .1f}, p + Vec3{side, .4f, .1f}, .018f, rail, 5);
            box(v, p + Vec3{-.06f, .754f, -.4f}, {.22f, .008f, .28f}, hex(0xd3d5c9));
            for (int line = 0; line < 5; ++line)
              box(v, p + Vec3{-.06f, .76f, -.49f + line * .04f}, {.16f, .002f, .003f},
                  hex(0x71838a));
            cylinder(v, p + Vec3{.14f, .76f, -.45f}, p + Vec3{.2f, .76f, -.32f}, .006f,
                     hex(0xd9b067), 5);
          } else if (f.kind == FacilityKind::Locker) {
            const StorageLease *lease = nullptr;
            for (const auto &l : w.storageLeases)
              if (!l.released && l.facility == f.id && l.slot == station) {
                lease = &l;
                break;
              }
            Vec3 c = p + Vec3{0, .6f, -.6f};
            Color paint = hex(lease ? 0x586f72 : 0x48575e);
            box(v, c + Vec3{-.44f, 0, 0}, {.04f, 1.2f, .5f}, paint);
            box(v, c + Vec3{.44f, 0, 0}, {.04f, 1.2f, .5f}, paint);
            box(v, c + Vec3{0, 0, -.24f}, {.86f, 1.2f, .035f}, paint);
            for (float shelf : {-.59f, -.31f, -.03f, .25f, .59f})
              box(v, c + Vec3{0, shelf, 0}, {.86f, .03f, .5f}, paint);
            float open = 0;
            if (lease) {
              auto [door, inserted] = lockerAnimation.try_emplace(lease->id, float(lease->open));
              door->second += (float(lease->open) - door->second) * (1 - std::exp(-sceneDelta * 9));
              open = door->second;
              if (open > .1f)
                for (Id id : lease->items) {
                  const auto &item = w.items[id];
                  itemPresentationPositions[id] = item.pos;
                  Color color = palette(int(item.kind) % 8);
                  if (item.durability <= 0)
                    color = hex(0x292b29);
                  box(v, item.pos, {.17f, item.kind == ItemKind::Food ? .09f : .04f, .12f}, color);
                }
            }
            if (open < .99f) {
              box(v, c + Vec3{-.43f * open, 0, .265f}, {.86f * (1 - open), 1.16f, .025f}, paint);
              box(v, c + Vec3{.25f - .72f * open, 0, .285f}, {.025f, .12f, .018f}, hex(0xc6ad72));
            }
          } else if (f.kind == FacilityKind::Laundry) {
            Vec3 machine = p + Vec3{0, 0, -.65f};
            box(v, machine + Vec3{0, .45f, 0}, {.65f, .9f, .55f}, ceramic);
            cylinder(v, machine + Vec3{0, .45f, .27f}, machine + Vec3{0, .45f, .3f}, .21f, dark,
                     12);
            box(v, machine + Vec3{.2f, .79f, .29f}, {.11f, .06f, .02f}, hex(0x94b9a8));
          } else if (f.kind == FacilityKind::Food || f.kind == FacilityKind::Cafe) {
            box(v, p + Vec3{0, .42f, 0}, {.5f, .09f, .5f}, hex(0x827c67));
            box(v, p + Vec3{0, .74f, -.55f}, {.67f, .08f, .5f}, hex(0x9e9580));
            cylinder(v, p + Vec3{0, .8f, -.55f}, p + Vec3{0, .84f, -.55f}, .18f, ceramic, 10);
            sphere(v, p + Vec3{0, .85f, -.55f}, {.12f, .035f, .12f}, hex(0x927146), 4, 6);
          } else if (f.kind == FacilityKind::Infirmary) {
            box(v, p + Vec3{0, .5f, .35f}, {.62f, .12f, 1.45f}, hex(0x8cafaa));
            box(v, p + Vec3{0, .6f, -.23f}, {.51f, .12f, .3f}, ceramic);
          } else if (f.kind == FacilityKind::Arcade || f.kind == FacilityKind::Terminal ||
                     f.kind == FacilityKind::Library) {
            Vec3 desk = p + Vec3{0, 0, -.65f};
            box(v, desk + Vec3{0, .75f, 0}, {.65f, .12f, .5f}, hex(0x7b796a));
            box(v, desk + Vec3{0, 1.16f, -.15f}, {.52f, .36f, .05f}, dark);
            box(v, desk + Vec3{0, 1.16f, -.11f}, {.44f, .28f, .02f}, hex(0x80b4bc));
          }
        }
      }
    auto showFootprint = [&](int width, int depth, Color color) {
      float x = width * .5f, z = depth * .5f, y = currentFloor * 3.f + .08f;
      std::array<Vec3, 4> corners = {{{-x, y, -z}, {x, y, -z}, {x, y, z}, {-x, y, z}}};
      for (std::size_t i = 0; i < corners.size(); ++i)
        cylinder(v, corners[i], corners[(i + 1) % corners.size()], .075f, color, 6);
    };
    const bool reviewingPlan = reviewingStructure();
    if (!reviewingPlan && drawerOpen && tab == 4) {
      auto outline = [&](const Obstacle &plot) {
        float y = currentFloor * 3.f + .06f;
        std::array<Vec3, 4> corners = {{{plot.min.x, y, plot.min.z}, {plot.max.x, y, plot.min.z},
                                        {plot.max.x, y, plot.max.z}, {plot.min.x, y, plot.max.z}}};
        for (std::size_t i = 0; i < corners.size(); ++i)
          cylinder(v, corners[i], corners[(i + 1) % corners.size()], .055f, hex(0x76c0a7), 6);
      };
      if (!housingDraft && facilityDraft && facilityDraft->floor == currentFloor &&
          facilityDraft->actor == w.player)
        outline(w.facilityPlot(facilityDraft->quote.site));
      if (housingDraft && housingDraft->floor == currentFloor && housingDraft->actor == w.player &&
          housingDraft->kind == HousingWorkKind::BuildBed)
        outline(w.bedPlot(housingDraft->quote.site));
    }
    for (const auto &job : w.structuralWorks)
      if (job.floor == currentFloor && activeStructuralPlan(job) &&
          (!reviewingPlan || job.id == inspectedStructure)) {
        if (job.wall != none) {
          const auto &wall = w.interiorWalls[job.wall];
          cylinder(v, wall.a + Vec3{0, .05f, 0}, wall.b + Vec3{0, .05f, 0}, .04f, hex(0xddba6a), 5);
          for (auto p : {wall.a, wall.b})
            cylinder(v, p, p + Vec3{0, 2.7f, 0}, .035f, hex(0xddba6a), 5);
        }
         if (job.kind == StructuralKind::CutSlab || job.kind == StructuralKind::FillSlab ||
             (job.kind == StructuralKind::RepairStructure && job.wall == none)) {
          const auto &cut = job.opening;
          float y = job.floor * 3.f + .06f;
          std::array<Vec3, 4> corners = {{{cut.x0, y, cut.z0}, {cut.x1, y, cut.z0},
                                           {cut.x1, y, cut.z1}, {cut.x0, y, cut.z1}}};
          for (std::size_t i = 0; i < corners.size(); ++i)
            cylinder(v, corners[i], corners[(i + 1) % corners.size()], .055f,
                     hex(job.kind == StructuralKind::CutSlab ? 0xddba6a : 0x76c0a7), 6);
        } else if (reviewingPlan && isWholeFloorWork(job)) {
          const auto &plan = w.floorPlans[job.floor];
          showFootprint(plan.width, plan.depth,
                        hex(job.kind == StructuralKind::RemoveFloor ? 0xddba6a : 0x76c0a7));
        }
        box(v, job.site + Vec3{0, .45f, -.8f}, {.9f, .9f, .08f}, hex(0xd4ad63));
      }
    if (!reviewingPlan && drawerOpen && tab == 4 && expansionFloor == currentFloor &&
        surveyedExpansion && w.floorPlans[currentFloor].deck)
      showFootprint(surveyedExpansion->width, surveyedExpansion->depth, hex(0x76c0a7));
    for (const auto &expansion : w.expansions)
      if (!reviewingPlan && expansion.floor == currentFloor && !expansion.complete)
        showFootprint(expansion.width, expansion.depth, hex(0x76c0a7));
    if (currentFloor == 0 && w.config.layoutVersion > 1) {
      float front = w.layout(0).halfDepth();
      // A framed entrance hall with marked circulation aisles and service booths.
      for (int side : {-1, 1})
        for (float z = front - 92; z < front - 10; z += 14) {
          box(v, {side * 49.f, 1.5f, z}, {.35f, 3, .35f}, steel);
          box(v, {side * 25.f, 2.75f, z}, {48, .18f, .25f}, steel);
        }
      for (auto &f : w.facilities)
        if (!f.demolished && f.floor == 0 && f.kind != FacilityKind::Parking &&
            f.kind != FacilityKind::Dealership && f.kind != FacilityKind::Ramp &&
            f.kind != FacilityKind::FreightLift) {
          Color trim = f.kind == FacilityKind::Infirmary   ? hex(0x7ea89a)
                       : f.kind == FacilityKind::Reception ? hex(0xc6a76d)
                                                           : hex(0x65818a);
          box(v, f.pos + Vec3{0, 2.35f, -.5f}, {3.2f, .2f, 2.1f}, trim);
          for (int side : {-1, 1})
            box(v, f.pos + Vec3{side * 1.5f, 1.2f, -1.3f}, {.08f, 2.4f, .08f}, steel);
          if (f.kind == FacilityKind::Terminal || f.kind == FacilityKind::Reception) {
            box(v, f.pos + Vec3{.4f, 1.5f, 0}, {.55f, .36f, .06f}, hex(0x203e4b));
            box(v, f.pos + Vec3{.4f, 1.48f, .04f}, {.46f, .25f, .01f}, hex(0x7ea6a5));
          }
          if (f.kind == FacilityKind::FireStation) {
            box(v, f.pos + Vec3{1.5f, .8f, 0}, {.7f, 1.6f, .7f}, hex(0xa7422b));
            for (int n = 0; n < std::min(4, f.stock); ++n)
              cylinder(v, f.pos + Vec3{-1.3f + n * .45f, .2f, .2f},
                       f.pos + Vec3{-1.3f + n * .45f, .85f, .2f}, .13f, hex(0xbe4735), 8);
          }
          if (f.kind == FacilityKind::Water)
            for (int i = 0; i < 3; ++i)
              cylinder(v, f.pos + Vec3{-.6f + i * .6f, 1.2f, 0},
                       f.pos + Vec3{-.6f + i * .6f, 1.7f, 0}, .15f, hex(0x6092a2), 8);
        }
      for (int side : {-1, 1}) {
        assets.append(v, "painted_wooden_table", {side * 18.f, 0, front - 42}, 1, 0);
        assets.append(v, "plastic_monobloc_chair_01", {side * 18.f, 0, front - 40.5f}, 1, 3.14159f);
      }

      float z = w.layout(0).halfDepth() - 46;
      for (int side : {-1, 1})
        for (int row = 0; row < 3; ++row) {
          box(v, {side * 6.f, .4f, z - row * 3}, {3, .16f, .7f}, hex(0x8c8b79));
          box(v, {side * 6.f, .8f, z - row * 3 + .32f}, {3, .7f, .08f}, hex(0x566c72));
          for (int leg : {-1, 1})
            box(v, {side * 6.f + leg * 1.2f, .2f, z - row * 3}, {.08f, .4f, .6f}, steel);
        }
      float entrance = w.layout(0).entrance().z;
      for (int side : {-1, 1})
        box(v, {side * 7.f, 1.4f, entrance}, {.3f, 2.8f, 1.2f}, steel);
      box(v, {0, 2.7f, entrance}, {14, .45f, 1.2f}, hex(0x325965));
      for (float p = 36; p < entrance; p += 8) {
        box(v, {0, .012f, p}, {.12f, .018f, 3}, hex(0xa58f65));
        for (int side : {-1, 1})
          ceilingLight({side * 12.f, 2.86f, p}, hex(0xd7e7ec));
      }
    }
    for (auto &project : w.projects)
      if (project.newConstruction && project.state != ProjectState::Completed) {
        auto &f = w.facilities[project.facility];
        if (f.floor < first || f.floor >= last)
          continue;
        Color construction = hex(0xc8a35c);
        for (int a : {-1, 1})
          for (int b : {-1, 1}) {
            auto p = f.pos + Vec3{a * 2.f, 0, b * 1.6f};
            cylinder(v, p, p + Vec3{0, 2.6f, 0}, .05f, construction, 5);
            cylinder(v, p + Vec3{0, 2.5f, 0}, p + Vec3{-a * 4.f, 2.5f, 0}, .04f, rail, 5);
          }
        if (project.materialsDelivered) {
          float progress =
              std::clamp(float(1 - project.remaining / (6 * 3600 + f.stations * 1800)), 0.f, 1.f);
          box(v, f.pos + Vec3{0, .1f + progress * .45f, 0}, {1.8f, .2f + progress * .9f, 1.2f},
              hex(0x847c66));
        }
      }
    for (auto &project : w.expansions)
      if (!project.complete && project.floor >= first && project.floor < last) {
        for (int side : {-1, 1}) {
          auto p = project.site + Vec3{side * 2.f, 0, 0};
          cylinder(v, p, p + Vec3{0, 2.5f, 0}, .06f, hex(0xcba65c), 6);
          cylinder(v, p + Vec3{0, 1, 0}, p + Vec3{0, 1, -4}, .05f, hex(0xcba65c), 6);
        }
      }
    for (const auto &bay : w.parking)
      if (currentFloor < 3) {
        for (int side : {-1, 1})
          box(v, bay.pos + Vec3{side * 1.2f, .015f, 0}, {.05f, .025f, 4.4f},
              hex(bay.vehicle == none ? 0xb2bda4 : 0xb69261));
        box(v, bay.pos + Vec3{0, .015f, 2.2f}, {2.4f, .025f, .05f}, hex(0xb69261));
      }
    for (const auto &[fid, id] : w.activeFires) {
      const auto &fire = w.fires[id];
      Vec3 p = w.facilities[fid].pos;
      if (p.y >= ceilingCut || std::abs(p.y - floorY) > 12 || fire.contained)
        continue;
      std::size_t begin = v.size();
      float phase = float(glfwGetTime()) * 4;
      for (int n = 0; n < 7; ++n) {
        float height = (.5f + fire.heat * 1.6f) * (.8f + .2f * std::sin(phase * 2 + n));
        Vec3 at = p + Vec3{float(n % 3 - 1) * .55f, .7f + height * .5f, float(n / 3 - 1) * .4f};
        sphere(v, at, {.3f, height * .5f, .25f}, hex(n % 2 ? 0xf98322 : 0xffbf46), 4, 6);
      }
      for (std::size_t n = begin; n < v.size(); ++n)
        v[n].material.x = -2;
    }
    for (const auto &[actor, spray] : w.fireSprays) {
      Vec3 p = w.position(actor),
           target = w.facilities[w.fires[spray.fire].facility].pos + Vec3{0, 1.5f, 0};
      if (p.y >= ceilingCut || std::abs(p.y - floorY) > 12)
        continue;
      cylinder(v, p + Vec3{.2f, .6f, 0}, p + Vec3{.2f, 1.1f, 0}, .14f, hex(0xb24530), 8);
      for (int n = 0; n < 15; ++n) {
        float t = std::fmod(float(glfwGetTime()) * .8f + n / 15.f, 1.f);
        Vec3 at = p + Vec3{.2f, 1.3f, 0};
        at = at + (target - at) * t + Vec3{0, -.4f * t * t, 0};
        sphere(v, at, {.04f + t * .10f, .04f, .04f + t * .10f}, hex(0xcde3df), 3, 4);
      }
    }
    for (const auto &road : w.roads)
      if (road.active && road.from * 3.f < ceilingCut && road.to * 3.f > floorY - 12 &&
          road.from * 3.f < floorY + 15) {
        for (int floor : {road.from, road.to}) {
          if (std::abs(floor * 3.f - floorY) > 12 || floor * 3.f >= ceilingCut)
            continue;
          Vec3 terminal{road.pos.x + road.width / 2 + 1.3f, floor * 3.f,
                        road.pos.z + (road.kind == RoadKind::Ramp
                                          ? (floor == road.to ? road.length : 0.f)
                                          : -road.length / 2 - 1.f)};
          box(v, terminal + Vec3{0, .6f, 0}, {.35f, 1.2f, .3f}, hex(0x263e46));
          box(v, terminal + Vec3{0, 1.18f, -.16f}, {.28f, .24f, .02f}, hex(0x8bd1be));
        }
        if (road.kind == RoadKind::Ramp) {
          Vec3 a = road.pos + Vec3{-road.width / 2, .01f, 0},
               b = road.pos + Vec3{road.width / 2, .01f, 0},
               c = road.pos + Vec3{road.width / 2, 3.01f, road.length},
               d = road.pos + Vec3{-road.width / 2, 3.01f, road.length};
          Vec3 n = normalized(cross(d - a, b - a));
          for (auto p : {a, d, b, b, d, c})
            v.push_back({p, hex(0x657179), 0, 0, n});
          for (int side : {-1, 1}) {
            auto low = road.pos + Vec3{side * (road.width / 2 + .1f), 1, 0},
                 high = low + Vec3{0, 3, road.length};
            cylinder(v, low, high, .06f, hex(0xd6b873), 6);
            for (float z = 0; z <= road.length; z += 3)
              cylinder(v, road.pos + Vec3{side * (road.width / 2 + .1f), z / road.length * 3, z},
                       road.pos + Vec3{side * (road.width / 2 + .1f), z / road.length * 3 + 1, z},
                       .05f, rail, 5);
          }
        } else {
          float h = w.freightHeight(road.id);
          box(v, {road.pos.x, h - .12f, road.pos.z}, {road.width, .24f, road.length},
              hex(0xb29b62));
          int firstGate = std::max(road.from, int(std::ceil((floorY - 12) / 3)));
          for (int floor = firstGate; floor <= road.to &&
               floor * 3.f < std::min(floorY + 12, ceilingCut); ++floor)
            if (w.freightGateClosed(road.id, floor))
              for (int side : {-1, 1})
                box(v, {road.pos.x, floor * 3.f + .65f,
                        road.pos.z + side * (road.length / 2 + .1f)},
                    {road.width, 1.3f, .15f}, hex(0x77694f));
          for (int side : {-1, 1})
            for (int end : {-1, 1})
              cylinder(v,
                       {road.pos.x + side * (road.width / 2 + .15f), road.from * 3.f,
                        road.pos.z + end * road.length / 2},
                       {road.pos.x + side * (road.width / 2 + .15f), road.to * 3.f + 3,
                        road.pos.z + end * road.length / 2},
                       .12f, steel, 7);
          for (int side : {-1, 1})
            cylinder(v, {road.pos.x + side * road.width / 2, h + .9f, road.pos.z - road.length / 2},
                     {road.pos.x + side * road.width / 2, h + .9f, road.pos.z + road.length / 2},
                     .06f, hex(0xe6bf6d), 6);
        }
      }
    for (const auto &car : w.vehicles)
      if (std::abs(car.pos.y - floorY) < 7 && car.pos.y < ceilingCut) {
        std::vector<Vertex> mesh;
        bool small = car.kind <= VehicleKind::Scooter;
        Color paint = palette(car.look.primary);
        if (small) {
          cylinder(mesh, {0, .45f, -.65f}, {0, .45f, .65f}, .06f, paint, 6);
          cylinder(mesh, {0, .45f, -.65f}, {0, 1.05f, -.5f}, .05f, paint, 6);
          cylinder(mesh, {-.25f, 1.05f, -.5f}, {.25f, 1.05f, -.5f}, .04f, steel, 6);
          box(mesh, {0, .8f, .25f}, {.35f, .1f, .45f}, hex(0x28353c));
          for (float z : {-.65f, .65f})
            sphere(mesh, {0, .3f, z}, {.08f, .3f, .3f}, hex(0x222a30), 6, 8);
        } else {
          std::string asset = car.kind == VehicleKind::DeliveryVan ? "van" : "sedan";
          const auto &bounds = assets.meshes.at(asset);
          float scale = 3.5f / (bounds.maximum.z - bounds.minimum.z);
          assets.append(mesh, asset, {0, 0, 0}, scale, 0, paint);
        }
        if (car.towTruck) {
          cylinder(mesh, {0, .9f, 1}, {0, 2.3f, 1.8f}, .12f, hex(0xd4ad65), 8);
          cylinder(mesh, {0, 2.3f, 1.8f}, {0, 2.3f, 3.2f}, .1f, hex(0xd4ad65), 8);
        }
        Color trim = palette(car.look.secondary);
        if (car.look.accessory == 1) {
          box(mesh, {0, small ? 1.05f : 1.7f, .4f}, {small ? .6f : 1.3f, .12f, small ? .7f : 1.8f},
              trim);
          for (int side : {-1, 1})
            box(mesh, {side * (small ? .25f : .55f), small ? 1.1f : 1.77f, .4f},
                {.06f, .15f, small ? .7f : 1.8f}, trim);
        } else if (car.look.accessory == 2)
          box(mesh, {0, small ? 1.15f : 1.87f, .4f},
              {small ? .55f : 1.15f, .4f, small ? .6f : 1.55f}, trim);

        for (auto &vertex : mesh) {
          auto p = vertex.p;
          p = {p.x, p.y * std::cos(car.pitch) - p.z * std::sin(car.pitch),
               p.y * std::sin(car.pitch) + p.z * std::cos(car.pitch)};
          vertex.p = {car.pos.x + p.x * std::cos(car.yaw) - p.z * std::sin(car.yaw),
                      car.pos.y + p.y,
                      car.pos.z + p.x * std::sin(car.yaw) + p.z * std::cos(car.yaw)};
          auto n = vertex.normal;
          n = {n.x, n.y * std::cos(car.pitch) - n.z * std::sin(car.pitch),
               n.y * std::sin(car.pitch) + n.z * std::cos(car.pitch)};
          vertex.normal = {n.x * std::cos(car.yaw) - n.z * std::sin(car.yaw), n.y,
                           n.x * std::sin(car.yaw) + n.z * std::cos(car.yaw)};
          v.push_back(vertex);
        }
      }
    for (const auto &shot : w.shots)
      if (w.time - shot.time < 10) {
        cylinder(v, shot.from, shot.to, .015f, hex(0xf7d99b), 4);
        sphere(v, shot.from, {.09f, .07f, .12f}, hex(0xffe5b5), 4, 5);
      }
    for (const auto &shipment : w.freight)
      if (shipment.state == FreightState::Waiting || shipment.state == FreightState::Collecting ||
          shipment.state == FreightState::Lost) {
        if (shipment.readyAt > w.time) {
          Vec3 at = w.freightPosition(shipment.id);
          if (std::abs(at.y - floorY) < 15 && at.y < ceilingCut) {
            assets.append(v, "van", at, 1.4f, 1.5707963f, hex(0xa18d67));
            for (int side : {-1, 1})
              cylinder(v, at + Vec3{0, .1f, side * 1.4f}, at + Vec3{0, -.1f, side * 1.4f}, .35f,
                       hex(0x405965), 8);
          }
          continue;
        }

        auto &item = w.items[shipment.item];
        if (std::abs(item.pos.y - floorY) < 6 && item.pos.y < ceilingCut) {
          Color tint = cargoTint(item);
          float height = shipment.state == FreightState::Lost ? .12f : .8f;
          box(v, item.pos + Vec3{0, height / 2, 0}, {.9f, height, .9f}, tint);
          if (shipment.state != FreightState::Lost)
            box(v, item.pos + Vec3{0, .81f, 0}, {.13f, .025f, .91f}, hex(0xc5bfa0));
        }
      }
    for (int floor = std::max(0, int(std::floor((floorY - 12) / 3)));
         floor < w.config.floors && floor * 3.f < std::min(floorY + 12, ceilingCut); ++floor)
      if (auto gate = w.liftLandingGate(floor))
        box(v, (gate->min + gate->max) * .5f, gate->max - gate->min, hex(0x667e84));
    for (const auto &lift : w.lifts) {
      float y = w.liftHeight(lift.id);
      auto &facility = w.facilities[lift.facility];
      if (std::abs(y - floorY) < 12 && y < ceilingCut) {
        float half = w.liftHalfWidth();
        box(v, {0, y - LiftCar::deckThickness / 2, 0},
            {half * 2, LiftCar::deckThickness, LiftCar::halfDepth * 2}, hex(0x567078));
        box(v, {0, y + LiftCar::roofHeight - .07f, 0},
            {half * 2, .14f, LiftCar::halfDepth * 2}, hex(0x546e77));
        for (int side : {-1, 1})
          box(v, {0, y + 1.25f, side * 1.5f}, {half * 2, 2.5f, .12f}, hex(0x425d66));
        box(v, {-half, y + 1.25f, 0}, {.12f, 2.5f, 3.f}, hex(0x425d66));
        bool open = w.liftDoorsOpen(lift.id);
        float gap = open ? 1.35f : 0.f;
        for (int side : {-1, 1})
          box(v, {half, y + 1.25f, side * (.75f + gap)}, {.1f, 2.5f, 1.5f}, hex(0x94a5a6));
        if (open)
          box(v, {half + 1.2f, y - .04f, 0}, {2.4f, .08f, 2.7f}, hex(0xa69365));
        for (int side : {-1, 1})
          cylinder(v, {side * 3.f, y + 2.8f, 0},
                   {side * 3.f, std::max(y + 3, facility.stops.back() * 3.f + 4), 0}, .035f, rail,
                   5);
      }
    }
    for (const auto &a : w.ambulances) {
      Vec3 p = w.ambulancePosition(a.id);
      if (std::abs(p.y - floorY) > 9 || p.y >= ceilingCut)
        continue;
      assets.append(v, "ambulance", p, 1.5f, 1.5707963f);
      float flash = .4f + .6f * std::abs(std::sin(realTime * 8));
      box(v, p + Vec3{0, 2.5f, 0}, {.9f, .15f, .25f}, {flash, .12f, .12f, 1});
      for (int side : {-1, 1}) {
        cylinder(v, p + Vec3{0, .3f, side * 1.6f}, p + Vec3{0, .1f, side * 1.6f}, .36f,
                 hex(0x394f59), 8);
        if (a.state != RescueState::Idle)
          box(v, p + Vec3{0, -.2f, side * 1.6f}, {.35f, .5f, .35f}, hex(0x73c9d1, .7f));
      }
    }
    int detailedBodies = 0;
    Vec3 bodyFocus =
        firstPerson ? w.position(selected) : Vec3{cameraFocus.x, floorY, cameraFocus.z};
    for (const auto &b : w.remains)
      if (!b.cremated && !b.lost && b.ambulance == none) {
        Vec3 p = b.carrier == none ? b.pos : w.position(b.carrier) + Vec3{0, .7f, .9f};
        if (b.lift != none)
          p.y = w.lifts[b.lift].y;
        if (std::abs(p.y - floorY) > 6 || p.y >= ceilingCut)
          continue;
        if (length(p - bodyFocus) < 28 && detailedBodies++ < (renderer->isSoftware() ? 4 : 16)) {
          ++bodyFrames;
          const auto &r = w.residents[b.resident];
          CharacterStyle style;
          style.pattern = b.look.style;
          style.shirt = palette(b.look.primary);
          style.trousers = palette(b.look.secondary);
          style.skin = {.86f + float(r.id % 4) * .05f, .86f + float(r.id % 3) * .04f,
                        .85f + float(r.id % 5) * .03f, 1};
          style.height =
              (1.68f + float(r.id % 9) * .018f) * (r.age < 18 ? .55f + r.age * .025f : 1.f);
          std::string mesh = ((r.sex < 0 ? r.id % 2 : 1 - r.sex) ? "resident_Female" : "resident_Male");
          mesh += "_lod";
          float blend = 1;
          CharacterPose previous = CharacterPose::Dead;
          if (b.carrier == none && b.storage == none && b.lift == none &&
              deathGestures.contains(r.id)) {
            blend = std::clamp(float((glfwGetTime() - deathGestures[r.id]) / .55), 0.f, 1.f);
            previous =
                characterPoses.contains(r.id) ? characterPoses[r.id].current : CharacterPose::Fall;
          }
          Vec3 origin = p + Vec3{0, -.48f * blend, 0};
          if (gpuSkinning && !renderer->software) {
            auto request = assets.characterSkin(mesh, std::uint32_t(v.size()), origin, 0, previous,
                                                CharacterPose::Dead, blend, 0, 0, style);
            v.resize(v.size() + request.count);
            frameSkins.push_back(std::move(request));
          } else
            assets.appendCharacter(v, mesh, origin, 0, previous, CharacterPose::Dead, blend, 0, 0,
                                   style);
        } else {
          cylinder(v, p + Vec3{0, .18f, -.55f}, p + Vec3{0, .18f, .2f}, .19f,
                   palette(b.look.primary), 8);
          for (int side : {-1, 1})
            cylinder(v, p + Vec3{side * .12f, .16f, .1f}, p + Vec3{side * .14f, .12f, .85f}, .08f,
                     palette(b.look.secondary), 6);
          sphere(v, p + Vec3{0, .23f, -.77f}, {.17f, .17f, .18f}, hex(0xa6a08e));
        }
        if (b.carrier != none)
          box(v, p + Vec3{0, .02f, 0}, {.7f, .08f, 2}, hex(0x6b919d));
      }
    refreshLooseItems();
    for (const auto &level : w.floorPlans)
      for (auto [section, id] : level.slabDebris) {
        const auto &debris = w.items[id];
        if (debris.consumed || debris.carrier != none || std::abs(debris.pos.y - floorY) > 7 ||
            debris.pos.y >= ceilingCut)
          continue;
        box(v, debris.pos + Vec3{0, .13f, 0}, {.9f, .26f, .7f}, hex(0x92877a));
        orientedBox(v, debris.pos + Vec3{.19f, .29f, -.13f}, {.49f, .17f, .38f},
                    hex(0xb2a597), .45f);
      }
    for (const auto &work : w.structuralWorks)
      if (work.shored() && work.floor >= first && work.floor < last) {
        float y = work.floor * 3.f;
        for (float x : {work.opening.x0 + .25f, work.opening.x1 - .25f})
          for (float z : {work.opening.z0 + .25f, work.opening.z1 - .25f})
            box(v, {x, y - 1.45f, z}, {.19f, 2.6f, .19f}, hex(0xd79e55));
      }
    Vec3 itemFocus =
        firstPerson ? w.position(selected) : Vec3{cameraFocus.x, floorY, cameraFocus.z};
    int renderedItems = 0;
    auto drawLooseItem = [&](Id id) {
      const auto &item = w.items[id];
      Vec3 p = item.pos;
      if (item.carrier == none && !item.consumed)
        itemPresentationPositions[id] = p;
      if (item.consumed || item.carrier != none || item.storedAt != none ||
          item.reservedAt != none || length(p - itemFocus) > 40 || p.y >= ceilingCut ||
          renderedItems++ >= 256)
        return;
      Color color = item.durability <= 0 ? hex(0x363a38) : palette(item.look.primary);
      if (item.kind == ItemKind::Laptop) {
        box(v, p + Vec3{0, .025f, 0}, {.3f, .035f, .23f}, hex(0x47575c));
        box(v, p + Vec3{0, .043f, .015f}, {.25f, .004f, .15f}, hex(0x222c31));
        box(v, p + Vec3{0, .035f, -.105f}, {.3f, .055f, .018f}, color);
      } else if (item.kind == ItemKind::Phone) {
        box(v, p + Vec3{0, .015f, 0}, {.085f, .024f, .16f}, hex(0x30434b));
        box(v, p + Vec3{0, .028f, 0}, {.07f, .003f, .13f}, hex(0x708c8c));
      } else if (item.kind == ItemKind::Clothes) {
        box(v, p + Vec3{0, .045f, 0}, {.28f, .09f, .23f}, color);
        box(v, p + Vec3{0, .093f, -.04f}, {.12f, .006f, .12f}, palette(item.look.secondary));
      } else if (item.kind == ItemKind::Medicine) {
        cylinder(v, p + Vec3{0, .015f, 0}, p + Vec3{0, .13f, 0}, .045f, hex(0xb8c8b9), 8);
        cylinder(v, p + Vec3{0, .13f, 0}, p + Vec3{0, .15f, 0}, .048f, hex(0x40685d), 8);
      } else {
        box(v, p + Vec3{0, .055f, 0}, {.2f, .11f, .16f},
            item.kind == ItemKind::Food ? hex(0xad9b6d) : color);
        box(v, p + Vec3{0, .112f, 0}, {.045f, .004f, .16f}, hex(0x738d85));
      }
    };
    for (Id id : looseItemList)
      if (!w.airborneItems.contains(id))
        drawLooseItem(id);
    for (const auto &[id, _] : w.airborneItems)
      drawLooseItem(id);
    for (const auto &[actor, gesture] : pickupGestures) {
      if (actor < 0 || std::size_t(actor) >= w.residents.size() || gesture.item < 0 ||
          std::size_t(gesture.item) >= w.items.size())
        continue;
      const auto &item = w.items[gesture.item];
      const auto &r = w.residents[actor];
      Vec3 body = w.position(actor);
      if (item.carrier != actor || item.consumed || !r.alive || r.activity == Activity::Fighting ||
          std::abs(body.y - floorY) > 6 || length(body - bodyFocus) > 28)
        continue;
      float t = std::clamp(float((glfwGetTime() - gesture.began) / .7), 0.f, 1.f);
      float heading = characterHeading.contains(actor) ? characterHeading[actor] : 0;
      Vec3 forward{-std::sin(heading), 0, -std::cos(heading)},
          right{std::cos(heading), 0, -std::sin(heading)};
      Vec3 hand = body + Vec3{0, .95f, 0} + forward * .35f + right * .2f;
      if (firstPerson && actor == selected) {
        forward = {std::sin(playerYaw), 0, -std::cos(playerYaw)};
        right = {std::cos(playerYaw), 0, std::sin(playerYaw)};
        hand = body + firstPersonOffset + forward * .45f + right * .2f - Vec3{0, .35f, 0};
      }
      float travel = std::clamp(t / .65f, 0.f, 1.f), smooth = travel * travel * (3 - 2 * travel);
      Vec3 at = gesture.from * (1 - smooth) + hand * smooth +
                Vec3{0, std::sin(travel * 3.1415927f) * .12f, 0};
      float scale = t < .8f ? 1 : std::max(.01f, (1 - t) * 5);
      box(v, at, {.17f * scale, .05f * scale, .13f * scale}, palette(item.look.primary));
    }
    std::erase_if(itemPresentationPositions,
                  [&](const auto &entry) { return length(entry.second - bodyFocus) > 45; });
    float detailY = currentFloor * 3.f;
    for (int side : {-1, 1}) {

      assets.append(v, "painted_wooden_table", {side * 10.f, detailY, 7.5f}, 1, 0);
      assets.append(v, "plastic_monobloc_chair_01", {side * 10.f, detailY, 9}, 1, 3.14159265f);
    }
    for (Id home = 0; home < Id(w.housing.size()); ++home) {
      const auto &h = w.housing[home];
      if (!h.active || !h.custom || h.floor < first || h.floor >= last)
        continue;
      Vec3 p = w.homePosition(home);
      box(v, p + Vec3{0, .5f, 0}, {1.05f, .16f, 2.45f}, palette(h.decor.linen));
      box(v, p + Vec3{0, .65f, -.86f}, {.85f, .15f, .52f}, hex(0xd4d5c8));
      box(v, p + Vec3{0, .63f, .4f}, {1.f, .12f, 1.1f}, palette(h.decor.blanket));
      for (int a : {-1, 1})
        for (int b : {-1, 1})
          cylinder(v, p + Vec3{a * .57f, 0, b * 1.23f}, p + Vec3{a * .57f, .9f, b * 1.23f}, .045f,
                   palette(h.decor.frame), 5);
    }
    Id selectedHome = w.residentHomes[selected];
    if (selectedHome != none) {
      const auto &h = w.housing[selectedHome];
      if (h.floor == currentFloor) {
        Vec3 hp = w.homePosition(selectedHome);
        assets.append(v, "old_bed_frame", hp, 1, 0, palette(h.decor.frame));
        float &open = closetAnimation[selectedHome];
        open += (float(h.decor.closetOpen) - open) * (1 - std::exp(-sceneDelta * 7));
        assets.append(v, "painted_wooden_cabinet_02", hp + Vec3{2.2f, 0, .2f}, .9f, 0,
                      palette(h.decor.closet), open);
      }
    }
    assets.append(v, "metal_trash_can", {-18, detailY, 9.5f}, 1, 0);
    for (auto &facility : w.facilities)
      if (facility.floor == currentFloor && facility.kind == FacilityKind::Garbage) {
        assets.append(v, "metal_trash_can", facility.pos + Vec3{2, 0, 0}, 1.1f, 0);
        for (int n = 0; n < std::min(8, facility.waste / 10); ++n)
          sphere(v, facility.pos + Vec3{2 + float(n % 3) * .5f, .25f, 1 + float(n / 3) * .5f},
                 {.3f, .28f, .3f}, hex(0x3c4940), 5, 6);
      }
    for (auto &facility : w.facilities)
      if (facility.floor == currentFloor && facility.kind == FacilityKind::Infirmary)
        assets.append(v, "wheelchair_01", facility.pos + Vec3{0, 0, 2}, 1, 0);
    for (const auto &f : w.facilities)
      if (f.kind == FacilityKind::School && f.floor >= first && f.floor < last) {
        box(v, f.pos + Vec3{0, 1.3f, -.55f}, {1.85f, 1.1f, .06f}, hex(0x263d3c));
        for (int row = 0; row < 4; ++row)
          box(v, f.pos + Vec3{-.2f + row * .08f, 1.6f - row * .19f, -.512f},
              {1.2f - row * .16f, .014f, .006f}, hex(0xbbc6af));
      }
    std::map<Id, std::pair<Id, float>> handovers;
    float gestureDuration = float(1440 / w.config.dayMinutes) * 1.3f;
    int recent = 0;
    for (auto it = w.news.rbegin(); it != w.news.rend() && recent++ < 256; ++it) {
      if (w.time - it->time > gestureDuration)
        break;
      if (it->key != "autonomy.meal_shared" || it->subject < 0 || it->other < 0 ||
          std::size_t(it->subject) >= w.residents.size() ||
          std::size_t(it->other) >= w.residents.size() || !w.residents[it->subject].alive ||
          !w.residents[it->other].alive)
        continue;
      float phase = float((w.time - it->time) / gestureDuration) * 3.1415927f;
      handovers[it->subject] = {it->other, phase};
      handovers[it->other] = {it->subject, phase};
      Vec3 a = w.position(it->subject), b = w.position(it->other);
      if (std::abs(a.y - floorY) < 6.1f && length(a - b) < 3) {
        float blend = std::clamp(float((w.time - it->time) / gestureDuration), 0.f, 1.f);
        Vec3 parcel =
            a * (1 - blend) + b * blend + Vec3{0, 1.05f + std::sin(blend * 3.1415927f) * .08f, 0};
        box(v, parcel, {.2f, .08f, .16f}, hex(0xb8c49f));
      }
    }
    int count = 0;
    std::vector<Id> visible;
    for (const auto &r : w.residents)
      if (r.alive && r.present && w.position(r.id).y < ceilingCut &&
          std::abs(w.position(r.id).y - floorY) < 6.1f)
        visible.push_back(r.id);
    Vec3 viewCenter =
        firstPerson ? w.position(selected) : Vec3{cameraFocus.x, floorY, cameraFocus.z};
    std::sort(visible.begin(), visible.end(), [&](Id a, Id b) {
      return length(w.position(a) - viewCenter) < length(w.position(b) - viewCenter);
    });
    int detailedCharacters = 0, fullCharacters = 0;
    for (Id visibleId : visible) {
      auto &r = w.residents[visibleId];
      if (!r.alive || !r.present || r.ambulance != none || (firstPerson && r.id == selected))
        continue;
      Vec3 p = w.position(r.id);
      if (std::abs(p.y - floorY) > 6.1f || ++count > 640)
        continue;
      float phase =
          float(std::fmod(w.time / (1440 / w.config.dayMinutes), 1000.0)) * 5 + r.id * 1.7f;
      auto personal = w.personalUses.find(r.id);
      bool usingPersonal = personal != w.personalUses.end() && r.activity == Activity::Using;
      bool resting = r.activity == Activity::Sleeping ||
                     (usingPersonal && w.items[personal->second.item].kind == ItemKind::Fan);
      float personalTier = 0;
      if (usingPersonal && w.residentHomes[r.id] != none) {
        const auto &h = w.housing[w.residentHomes[r.id]];
        if (!h.custom)
          personalTier = float((h.bed / w.layout(r.home).tierSize()) % 2) * 1.25f;
      }
      if (usingPersonal) {
        auto kind = w.items[personal->second.item].kind;
        Vec3 prop = p + Vec3{.8f, .55f + personalTier, 0};
        if (kind == ItemKind::Fan) {
          box(v, prop, {.3f, .06f, .28f}, hex(0xb0bcb6));
          cylinder(v, prop, prop + Vec3{0, .3f, 0}, .025f, hex(0x667c82), 6);
          auto hub = prop + Vec3{0, .38f, 0};
          cylinder(v, hub, hub + Vec3{0, 0, .08f}, .18f, hex(0x667c82), 12);
          for (int blade = 0; blade < 3; ++blade) {
            float angle = phase * 4 + blade * 2.0944f;
            cylinder(v, hub + Vec3{0, 0, -.015f},
                     hub + Vec3{std::cos(angle) * .14f, std::sin(angle) * .14f, -.015f}, .03f,
                     hex(0xa6c6be), 5);
          }
        } else if (kind == ItemKind::RiceCooker) {
          box(v, prop, {.34f, .28f, .32f}, hex(0xd1d8cc));
          box(v, prop + Vec3{0, .17f, 0}, {.36f, .05f, .34f}, hex(0x506a6d));
          for (int steam = 0; steam < 3; ++steam)
            sphere(v, prop + Vec3{std::sin(phase + steam) * .04f, .3f + steam * .09f, 0},
                   {.035f, .06f, .035f}, hex(0xc2d3c9), 3, 5);
        }
      }
      float poseArrival = r.activity == Activity::Using && r.queuedAt != none ? .12f : .03f;
      bool moving =
          (!r.route.empty() && length(p - r.route.back().p) > poseArrival) || r.ladder >= 0;
      bool climbing = w.climbing(r.id);
      auto [blend, newBlend] = walkBlend.try_emplace(r.id, moving ? 1.f : 0.f);
      if (!paused && !newBlend)
        blend->second += ((moving ? 1.f : 0.f) - blend->second) * (1 - std::exp(-sceneDelta * 10));
      float stride = std::sin(phase) * .23f * blend->second;
      Appearance outfit = r.outfit == none ? Appearance{} : w.items[r.outfit].look;
      Color shirt = palette(outfit.primary), pants = palette(outfit.secondary),
            skin = hex(r.id % 2 ? 0xc19c7e : 0xb48c73);
      if (r.outfit != none) {
        float clean = .55f + .45f * w.items[r.outfit].cleanliness;
        shirt.r *= clean;
        shirt.g *= clean;
        shirt.b *= clean;
      }
      bool rescueGear =
          r.role == Role::Firefighter && (w.onShift(r.id) || r.task == TaskKind::FireResponse);
      if (rescueGear) {
        shirt = hex(0xb7793b);
        pants = hex(0x343c43);
      }
      Vec3 direction{0, 0, -1};
      if (r.task == TaskKind::FireResponse && r.target >= 0 &&
          std::size_t(r.target) < w.fires.size() && r.activity == Activity::Working)
        direction = w.facilities[w.fires[r.target].facility].pos - p;
      else if (r.role == Role::Teacher && r.activity == Activity::Working)
        direction = {0, 0, 1};
      else if (w.prisonRescues.contains(r.id))
        direction = w.position(w.prisonRescues.at(r.id).target) - p;
      else if (handovers.contains(r.id))
        direction = w.position(handovers.at(r.id).first) - p;
      else if (r.opponent != none && r.activity == Activity::Fighting)
        direction = w.position(r.opponent) - p;
      else if (!r.route.empty()) {
        std::size_t next = 1;
        if (w.crowd.contains(r.id))
          next = w.crowd.at(r.id).next;
        else
          while (next < r.route.size() && r.route[next].time < w.time)
            ++next;
        if (next < r.route.size())
          direction = r.route[next].p - p;
      }
      if (r.activity == Activity::Using && r.queuedAt != none &&
          w.facilities[r.queuedAt].kind == FacilityKind::Washbasin)
        direction = {0, 0, -1};
      if (climbing)
        direction = {0, 0, p.z > 0 ? 1.f : -1.f};
      float targetFacing = std::atan2(direction.x, -direction.z);
      auto [heading, inserted] = characterHeading.try_emplace(r.id, targetFacing);
      if (!inserted && !paused) {
        float difference = std::remainder(targetFacing - heading->second, 6.2831853f);
        heading->second += difference * (1 - std::exp(-sceneDelta * 12));
      }
      float facing = heading->second, co = std::cos(facing), si = std::sin(facing);
      CharacterPose pose = moving ? CharacterPose::Walk : CharacterPose::Idle;
      if (resting || r.carriedBy != none)
        pose = CharacterPose::Sleep;
      else if (climbing)
        pose = CharacterPose::Climb;
      else if (w.looseBodies.contains(r.id))
        pose = CharacterPose::Fall;
      else if (r.activity == Activity::Jailed)
        pose = CharacterPose::Sit;
      else if (r.surrendered && !moving)
        pose = CharacterPose::Surrender;
      else if (r.activity == Activity::Fighting) {
        pose = CharacterPose::Fight;
        auto victim = w.looseBodies.find(r.opponent);
        float since = float((w.time - (r.nextHit - 20)) / (1440 / w.config.dayMinutes));
        if (victim != w.looseBodies.end() && victim->second.pusher == r.id && since >= 0 &&
            since < .5f)
          pose = CharacterPose::Push;
      } else if (r.carrying != none)
        pose = CharacterPose::Carry;
      else if (!moving && usingPersonal)
        pose = CharacterPose::Eat;
      else if (!moving && r.activity == Activity::Working)
        pose = w.prisonRescues.contains(r.id) ? CharacterPose::Rescue
               : r.role == Role::Teacher      ? CharacterPose::Teach
                                              : CharacterPose::Work;
      else if (!moving && handovers.contains(r.id)) {
        pose = CharacterPose::Handover;
        phase = handovers.at(r.id).second;
      } else if (!moving && r.activity == Activity::Using && r.queuedAt != none) {
        auto kind = w.facilities[r.queuedAt].kind;
        if (kind == FacilityKind::Infirmary)
          pose = CharacterPose::Sleep;
        else if (kind == FacilityKind::Food || kind == FacilityKind::Cafe)
          pose = CharacterPose::Eat;
        else if (kind == FacilityKind::School)
          pose = CharacterPose::Study;
        else if (kind == FacilityKind::Toilet || kind == FacilityKind::Cinema ||
                 kind == FacilityKind::Terminal)
          pose = CharacterPose::Sit;
        else
          pose = CharacterPose::Work;
      }
      auto pickup = pickupGestures.find(r.id);
      bool pickupActive = pickup != pickupGestures.end() && !moving &&
                          r.activity != Activity::Fighting && !resting &&
                          !w.looseBodies.contains(r.id);
      if (pickupActive) {
        ++pickupFrames;
        pose = pickup->second.storage ? CharacterPose::Handover : CharacterPose::Pickup;
        phase =
            float(std::clamp((glfwGetTime() - pickup->second.began) / .7, 0.0, 1.0)) * 3.1415927f;
      }
      auto [transition, newPose] = characterPoses.try_emplace(r.id, PoseTransition{pose, pose, 1});
      if (transition->second.current != pose) {
        transition->second.previous = transition->second.current;
        transition->second.current = pose;
        transition->second.blend = 0;
      }
      if (!paused || pickupActive)
        transition->second.blend = std::min(1.f, transition->second.blend + sceneDelta * 3);
      if (length(p - viewCenter) < 22 && detailedCharacters++ < (renderer->software ? 8 : 64)) {
        CharacterStyle style;
        style.pattern = outfit.style;
        style.shirt = shirt;
        style.trousers = pants;
        style.skin = {.86f + float(r.id % 4) * .05f, .86f + float(r.id % 3) * .04f,
                      .85f + float(r.id % 5) * .03f, 1};
        style.height =
            (1.68f + float(r.id % 9) * .018f) * (r.age < 18 ? .55f + r.age * .025f : 1.f);
        if (usingPersonal && !resting)
          p.y += personalTier;
        if (resting) {
          Id home = w.residentHomes[r.id];
          if (home != none && !w.housing[home].custom)
            p.y += float((w.housing[home].bed / w.layout(r.home).tierSize()) % 2) * 1.25f;
          facing = 0;
        }
        if (r.carriedBy != none) {
          box(v, p, {.68f, .08f, 1.95f}, hex(0x73939f));
          p.y -= .49f;
        }
        float animationPhase =
            pose == CharacterPose::Push
                ? 3.1415927f * std::clamp(float((w.time - (r.nextHit - 20)) /
                                                (1440 / w.config.dayMinutes) / .5),
                                          0.f, 1.f)
            : pose == CharacterPose::Fight
                ? (w.hasGun(r.id)
                       ? 3.1415927f
                       : 3.1415927f * (1 - std::clamp(float((r.nextHit - w.time) / 20), 0.f, 1.f)))
                : phase;
        std::string characterMesh =
            (r.sex < 0 ? r.id % 2 : 1 - r.sex) ? "resident_Female" : "resident_Male";
        if (renderer->software || length(p - viewCenter) > 5 || fullCharacters++ >= 4)
          characterMesh += "_lod";
        if (gpuSkinning && !renderer->software) {
          auto request = assets.characterSkin(
              characterMesh, std::uint32_t(v.size()), p, facing, transition->second.previous, pose,
              transition->second.blend, animationPhase, blend->second, style);
          v.resize(v.size() + request.count);
          frameSkins.push_back(std::move(request));
        } else {
          assets.appendCharacter(v, characterMesh, p, facing, transition->second.previous, pose,
                                 transition->second.blend, animationPhase, blend->second, style);
        }
        std::size_t accessories = v.size();
        if (usingPersonal && !resting)
          sphere(v, p + Vec3{.2f, .94f, -.28f}, {.13f, .07f, .13f}, hex(0xd9dfd0), 4, 8);
        if (rescueGear && pose != CharacterPose::Sleep && pose != CharacterPose::Sit &&
            pose != CharacterPose::Eat) {
          box(v, p + Vec3{0, style.height - .01f, 0}, {.36f, .14f, .37f}, hex(0xcba65c));
          cylinder(v, p + Vec3{0, .8f, .26f}, p + Vec3{0, 1.35f, .26f}, .14f, hex(0xc5b994), 8);
        }
        if (r.carrying != none)
          box(v, p + Vec3{0, 1.f, -.4f}, {.55f, .4f, .4f}, cargoTint(w.items[r.carrying]));
        if (r.activity == Activity::Fighting && w.hasGun(r.id)) {
          box(v, p + Vec3{.28f, 1.4f, -.45f}, {.09f, .12f, .32f}, hex(0x25343c));
          box(v, p + Vec3{.28f, 1.31f, -.37f}, {.08f, .16f, .1f}, hex(0x3b413e));
        }
        if (pose != CharacterPose::Sleep && pose != CharacterPose::Sit &&
            pose != CharacterPose::Eat) {
          if (r.role == Role::Warden || outfit.accessory == 1)
            box(v, p + Vec3{0, style.height - .03f, 0}, {.32f, .1f, .33f}, hex(0x364f60));
          if (r.role == Role::Courier || outfit.accessory == 2)
            box(v, p + Vec3{0, 1.1f, .24f}, {.38f, .5f, .2f}, palette(outfit.secondary));
        }
        for (std::size_t i = accessories; i < v.size(); ++i) {
          auto q = v[i].p - p, n = v[i].normal;
          v[i].p = p + Vec3{q.x * co - q.z * si, q.y, q.x * si + q.z * co};
          v[i].normal = {n.x * co - n.z * si, n.y, n.x * si + n.z * co};
        }
        continue;
      }
      if (r.carriedBy != none) {
        box(v, p, {.68f, .08f, 1.95f}, hex(0x73939f));
        box(v, p + Vec3{0, .16f, 0}, {.4f, .25f, 1.2f}, shirt);
        sphere(v, p + Vec3{0, .2f, -.74f}, {.17f, .19f, .17f}, skin);
        continue;
      }
      if (resting) {
        Id home = w.residentHomes[r.id];
        if (home != none)
          p.y += w.housing[home].custom
                     ? 0
                     : float((w.housing[home].bed / w.layout(r.home).tierSize()) % 2) * 1.25f;
        sphere(v, p + Vec3{0, .69f, -.7f}, {.18f, .19f, .18f}, skin);
        box(v, p + Vec3{0, .63f, 0}, {.43f, .26f, 1.05f}, shirt);
        continue;
      }
      if (r.activity == Activity::Using && r.queuedAt != none && !moving) {
        auto kind = w.facilities[r.queuedAt].kind;
        if (kind == FacilityKind::Infirmary) {
          sphere(v, p + Vec3{0, .75f, -.2f}, {.16f, .2f, .17f}, skin);
          box(v, p + Vec3{0, .69f, .35f}, {.42f, .25f, 1.f}, shirt);
          continue;
        }
        if (kind == FacilityKind::Toilet || kind == FacilityKind::Food ||
            kind == FacilityKind::Cafe || kind == FacilityKind::Cinema) {
          sphere(v, p + Vec3{0, 1.2f, 0}, {.16f, .2f, .17f}, skin);
          cylinder(v, p + Vec3{0, .5f, 0}, p + Vec3{0, .99f, 0}, .21f, shirt, 8);
          for (int side : {-1, 1}) {
            cylinder(v, p + Vec3{side * .13f, .5f, 0}, p + Vec3{side * .16f, .5f, -.35f}, .09f,
                     pants, 6);
            cylinder(v, p + Vec3{side * .16f, .5f, -.35f}, p + Vec3{side * .16f, .1f, -.36f}, .08f,
                     pants, 6);
          }
          float lift = (kind == FacilityKind::Food || kind == FacilityKind::Cafe)
                           ? (.5f + .5f * std::sin(phase)) * .3f
                           : 0;
          cylinder(v, p + Vec3{.24f, .95f, 0}, p + Vec3{.14f, .65f + lift, -.25f}, .07f, shirt, 6);
          cylinder(v, p + Vec3{-.24f, .95f, 0}, p + Vec3{-.2f, .62f, -.32f}, .07f, shirt, 6);
          continue;
        }
      }
      std::size_t bodyStart = v.size();
      sphere(v, p + Vec3{0, 1.58f, 0}, {.16f, .21f, .17f}, skin);
      sphere(v, p + Vec3{0, 1.72f, .01f}, {.164f, .105f, .17f}, hex(0x252829), 4, 7);
      if (length(p - viewCenter) < 22) {
        for (int side : {-1, 1}) {
          sphere(v, p + Vec3{side * .06f, 1.62f, -.157f}, {.035f, .018f, .013f}, hex(0xd8d5c7), 3,
                 5);
          sphere(v, p + Vec3{side * .06f, 1.62f, -.169f}, {.013f, .013f, .006f}, hex(0x343333), 3,
                 5);
        }
        sphere(v, p + Vec3{0, 1.57f, -.17f}, {.025f, .035f, .026f}, skin, 3, 5);
        box(v, p + Vec3{0, 1.51f, -.154f}, {.063f, .014f, .012f}, hex(0x855c4e));
      }
      cylinder(v, p + Vec3{0, .8f, 0}, p + Vec3{0, 1.35f, 0}, .22f, shirt, 8);
      for (int side : {-1, 1}) {
        Vec3 hip{side * .13f, .8f, 0};
        Vec3 foot{side * .14f, climbing ? .35f - side * stride : .1f,
                  climbing ? -.24f : -side * stride};
        Vec3 knee{side * .15f, climbing ? .62f - side * stride * .4f : .46f,
                  climbing ? -.36f : -side * stride * .55f - .045f};
        cylinder(v, p + hip, p + knee, .095f, pants, 6);
        cylinder(v, p + knee, p + foot, .08f, pants, 6);
      }
      cylinder(v, p + Vec3{-.25f, 1.3f, 0},
               p + Vec3{-.29f, climbing ? 1.65f + stride : .83f, climbing ? -.25f : -stride}, .07f,
               shirt, 6);
      cylinder(v, p + Vec3{.25f, 1.3f, 0},
               p + Vec3{.29f,
                        climbing                           ? 1.65f - stride
                        : r.activity == Activity::Fighting ? 1.4f
                                                           : .83f,
                        climbing ? -.25f
                        : r.activity == Activity::Fighting
                            ? -.35f - .45f * std::sin(std::clamp(float((r.nextHit - w.time) / 20),
                                                                 0.f, 1.f) *
                                                      3.14159f)
                            : stride},
               .07f, shirt, 6);
      if (outfit.style == 1) {
        box(v, p + Vec3{0, 1.12f, -.21f}, {.065f, .49f, .03f}, palette(outfit.secondary));
        box(v, p + Vec3{-.12f, 1.f, -.21f}, {.12f, .12f, .04f}, palette(outfit.secondary));
      } else if (outfit.style == 2)
        sphere(v, p + Vec3{0, 1.43f, .07f}, {.24f, .2f, .23f}, shirt, 5, 8);
      if (outfit.accessory == 1) {
        box(v, p + Vec3{0, 1.75f, 0}, {.35f, .09f, .36f}, pants);
        box(v, p + Vec3{0, 1.72f, -.19f}, {.33f, .04f, .22f}, pants);
      }
      if (outfit.accessory == 2)
        box(v, p + Vec3{0, 1.13f, .25f}, {.36f, .48f, .2f}, palette(outfit.secondary));
      if (r.activity == Activity::Fighting && w.hasGun(r.id)) {
        box(v, p + Vec3{.28f, 1.4f, -.45f}, {.09f, .12f, .32f}, hex(0x25343c));
        box(v, p + Vec3{.28f, 1.31f, -.37f}, {.08f, .16f, .1f}, hex(0x3b413e));
      }
      if (r.activity == Activity::Using)
        box(v, p + Vec3{.25f, 1.3f, -.3f}, {.13f, .2f, .13f}, hex(0xe0d8b8));
      if (r.activity == Activity::Working && (r.role == Role::Builder || r.role == Role::Repairer))
        cylinder(v, p + Vec3{.28f, 1.1f, -.15f}, p + Vec3{.28f, 1.5f + std::sin(phase) * .2f, -.4f},
                 .04f, hex(0xbca073), 6);
      if (r.carrying != none)
        box(v, p + Vec3{0, 1.f, -.4f}, {.55f, .4f, .4f}, cargoTint(w.items[r.carrying]));
      if (r.role == Role::Courier)
        box(v, p + Vec3{0, 1.1f, .26f}, {.43f, .56f, .2f}, hex(0xab7954));
      for (int side : {-1, 1})
        box(v,
            p + Vec3{side * .14f, climbing ? .3f - side * stride : .07f,
                     climbing ? -.32f : -.08f - side * stride},
            {.18f, .14f, .32f}, hex(0x293334));
      if (r.role == Role::Warden) {
        box(v, p + Vec3{0, 1.8f, 0}, {.36f, .1f, .36f}, hex(0x364f60));
        box(v, p + Vec3{-.1f, 1.25f, -.22f}, {.07f, .09f, .02f}, hex(0xd9bd7b));
      }
      for (std::size_t i = bodyStart; i < v.size(); ++i) {
        auto q = v[i].p - p, n = v[i].normal;
        v[i].p = p + Vec3{q.x * co - q.z * si, q.y, q.x * si + q.z * co};
        v[i].normal = {n.x * co - n.z * si, n.y, n.x * si + n.z * co};
      }
    }
  }
  Mat4 camera() {
    Vec3 target{cameraFocus.x, currentFloor * 3.f + 2 + observerHeight, cameraFocus.z}, eye;
    if (firstPerson && world) {
      const auto &r = world->residents[selected];
      Vec3 offset{0, 1.6f, 0};
      bool personal = world->personalUses.contains(selected) && r.activity == Activity::Using;
      bool rest =
          personal && world->items[world->personalUses.at(selected).item].kind == ItemKind::Fan;
      if (r.activity == Activity::Sleeping || rest) {
        offset = {0, .8f, -.7f};
        Id home = world->residentHomes[selected];
        if (home != none && !world->housing[home].custom)
          offset.y +=
              float((world->housing[home].bed / world->layout(r.home).tierSize()) % 2) * 1.25f;
      } else if (personal) {
        offset = {0, 1.12f, 0};
        Id home = world->residentHomes[selected];
        if (home != none && !world->housing[home].custom)
          offset.y +=
              float((world->housing[home].bed / world->layout(r.home).tierSize()) % 2) * 1.25f;
      } else if (r.carriedBy != none)
        offset = {0, .3f, -.7f};
      else if (r.activity == Activity::Using && r.queuedAt != none) {
        auto kind = world->facilities[r.queuedAt].kind;
        if (kind == FacilityKind::Infirmary)
          offset = {0, .8f, -.7f};
        else if (kind == FacilityKind::Toilet || kind == FacilityKind::Food ||
                 kind == FacilityKind::Cafe || kind == FacilityKind::Cinema ||
                 kind == FacilityKind::Terminal)
          offset.y = 1.15f;
      }
      if (cameraResident != selected) {
        cameraResident = selected;
        firstPersonOffset = offset;
        firstPersonFollow.reset();
        cameraUpdated = ~std::uint64_t(0);
      }
      if (cameraUpdated != viewFrame) {
        firstPersonOffset =
            firstPersonOffset + (offset - firstPersonOffset) * (1 - std::exp(-sceneDelta * 8));
        Vec3 body = world->position(selected);
        bool grounded = !world->looseBodies.contains(selected) && !world->climbing(selected) &&
                        r.vehicle == none && r.lift == none && r.ambulance == none &&
                        r.carriedBy == none &&
                        std::abs(body.y - std::round(body.y / 3) * 3) < .025f;
        Vec3 anchor = firstPersonFollow.update(body, sceneDelta, grounded);
        // Never let presentation smoothing put the eye across a wall or furnishing.
        if (!world->lineOfSight(body + firstPersonOffset, anchor + firstPersonOffset)) {
          firstPersonFollow.reset();
          firstPersonFollow.update(body, 0, false);
        }
        cameraUpdated = viewFrame;
      }
      eye = firstPersonFollow.anchor + firstPersonOffset;
      target = eye + Vec3{std::sin(playerYaw) * std::cos(playerPitch), std::sin(playerPitch),
                          -std::cos(playerYaw) * std::cos(playerPitch)};
    } else {
      eye = observerEye(target, orbit, pitch, distance);
    }
    cameraEye = eye;
    return mul(observerProjection(float(ui.width), float(ui.height),
                                  firstPerson ? 0 : 460 * drawerSlide,
                                  firstPerson ? preferences.fov * .01745329252f : 1.02f),
               lookAt(eye, target));
  }
  void endingPanel() {
    float width = std::min(600.f, float(ui.width) - 48), height = 310;
    float x = (ui.width - width) / 2, y = (ui.height - height) / 2;
    ui.enabled = true;
    ui.fill({0, 0, float(ui.width), float(ui.height)}, hex(0x080d14, .83f));
    ui.fill({x, y, width, height}, hex(0x18212a), 12);
    ui.text(x + 28, y + 27, t("end.title"), 28, hex(0xe5c299));
    ui.wrap(x + 28, y + 80, width - 56,
            t(world->endReason == "population-empty" ? "end.empty"
              : world->endReason == "player-died"    ? "end.died"
                                                     : "end.departed"),
            18, hex(0xc5d2cf));
    if (ui.button("endingSlotPrevious", {x + 28, y + 155, 36, 32}, "−"))
      slot = std::max(1, slot - 1);
    ui.text(x + 78, y + 164, t("save.slot") + " " + std::to_string(slot), 15, hex(0xd2ddd5));
    if (ui.button("endingSlotNext", {x + width - 64, y + 155, 36, 32}, "+"))
      slot = std::min(8, slot + 1);
    if (ui.button("endingLoad", {x + 28, y + 201, width - 56, 36}, t("save.browser_load"), true))
      openSaves(false);
    ui.enabled = true;
    if (ui.button("endingMenu", {x + 28, y + 249, width - 56, 34}, t("nav.menu"))) {
      menu = true;
      helpOpen = false;
      phone = false;
      drawerOpen = false;
      setFirstPerson(false);
      ui.blur();
    }
  }
  void frame(float dt, const std::filesystem::path &capture) {
    sceneDelta = dt;
    ++viewFrame;
    int width, height;
    glfwGetFramebufferSize(window, &width, &height);
    double mx, my;
    glfwGetCursorPos(window, &mx, &my);
    double rawMouseX = mx, rawMouseY = my;
    int logicalW, logicalH;
    glfwGetWindowSize(window, &logicalW, &logicalH);
    mx *= double(width) / std::max(1, logicalW);
    my *= double(height) / std::max(1, logicalH);
    float uiScale = std::min(
        {1.f, float(width) / (menu ? 1440.f : 1200.f), float(height) / (menu ? 900.f : 800.f)});
    uiScale = std::max(.1f, uiScale);
    width = int(width / uiScale);
    height = int(height / uiScale);
    mx /= uiScale;
    my /= uiScale;
    bool down = mouseState(GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
    bool click = down && !previousMouse;
    previousMouse = down;
    ui.begin(width, height, mx, my, click, dt);
    if (!menu && world && !world->gameOver && !phone && !helpOpen && !drawerOpen && !savesOpen &&
        !importOpen && !ui.typing() && !firstPerson) {
      if (mx < width - 20 && my > 85 && my < height - 145) {
        distance = std::clamp(distance * std::exp(-float(ui.scroll) * .12f), 2.5f, 1800.f);
        bool dragging = mouseState(GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS;
        if (dragging && observerDragging) {
          orbit = std::remainder(orbit + float(rawMouseX - observerMouseX) * .006f, 6.2831853f);
          pitch = std::clamp(pitch + float(rawMouseY - observerMouseY) * .003f, -1.35f, 1.35f);
        }
        observerDragging = dragging;
      }
      float pan = std::max(10.f, distance * .7f) * dt *
                  (keyState(GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ? 3.f : 1.f);
      Vec3 forward{-std::sin(orbit), 0, -std::cos(orbit)},
          right{std::cos(orbit), 0, -std::sin(orbit)}, move{};
      if (keyState(GLFW_KEY_W) == GLFW_PRESS)
        move = move + forward;
      if (keyState(GLFW_KEY_S) == GLFW_PRESS)
        move = move - forward;
      if (keyState(GLFW_KEY_A) == GLFW_PRESS)
        move = move - right;
      if (keyState(GLFW_KEY_D) == GLFW_PRESS)
        move = move + right;
      cameraFocus = cameraFocus + normalized(move) * pan;
      float vertical =
          float(keyState(GLFW_KEY_E) == GLFW_PRESS) - float(keyState(GLFW_KEY_Q) == GLFW_PRESS);
      if (world && vertical != 0)
        moveObserverHeight(currentFloor, observerHeight, vertical * pan, world->config.floors);
    } else {
      observerDragging = false;
    }
    observerMouseX = rawMouseX;
    observerMouseY = rawMouseY;
    if (!menu && world && !world->gameOver && !phone && !helpOpen && !drawerOpen && !savesOpen &&
        !importOpen && firstPerson && click && mx < width - 20 && my > 85 && my < height - 145) {
      mouseLocked = true;
      fireHeld = true;
      glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
      glfwGetCursorPos(window, &oldMx, &oldMy);
    }
    bool saveEscape = keyState(GLFW_KEY_ESCAPE) == GLFW_PRESS;
    if (importOpen && saveEscape && !savesEscapeHeld) {
      closeImporter();
      escapeHeld = true;
    } else if (savesOpen && saveEscape && !savesEscapeHeld) {
      closeSaves();
      escapeHeld = true;
    }
    savesEscapeHeld = saveEscape;
    if (!savesOpen && !importOpen)
      update(dt);
    updateFeedback();
    auto &scene = sceneGeometry;
    double sceneStart = glfwGetTime();
    scene.clear();
    frameSkins.clear();
    if (scene.capacity() < 250000)
      scene.reserve(250000);
    buildScene(scene, float(glfwGetTime()));
    if (!frameSkins.empty() && !renderer->canSkinVertices(scene.size())) {
      gpuSkinning = false;
      frameSkins.clear();
      scene.clear();
      buildScene(scene, float(glfwGetTime()));
      notify(t("graphics.skinning_fallback"));
    }
    renderer->setSkinRequests(std::move(frameSkins));
    sceneBuildSeconds += glfwGetTime() - sceneStart;
    distantFloors();
    if (world && world->gameOver && !menu) {
      phone = false;
      helpOpen = false;
      drawerOpen = false;
      drawerSlide = 0;
      mouseLocked = false;
      glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    }
    ui.enabled =
        !savesOpen && !importOpen && !phone && !helpOpen && (!world || !world->gameOver || menu);
    if (menu) {
      header();
      newWorld();
    } else {
      worldLabels();
      viewportHUD();
      drawerSlide += ((drawerOpen ? 1.f : 0.f) - drawerSlide) * std::min(1.f, dt * 18);
      if (drawerSlide > .005f) {
        bool enabled = ui.enabled;
        ui.enabled = enabled && drawerOpen;
        sidebar();
        if (drawerOpen && tab == 6)
          toolbar();
        ui.enabled = enabled;
      }
      if (world->gameOver && !savesOpen && !importOpen)
        endingPanel();
    }
    if (savesOpen)
      saveBrowser();
    if (importOpen)
      importPanel();
    if (phone)
      network();
    if (helpOpen && !menu)
      helpPanel();
    if (!toast.empty() && glfwGetTime() < toastUntil) {
      float toastWidth = std::min(float(width) - 48, 720.f);
      float lines =
          std::clamp(std::ceil(ui.textWidth(toast, 14) / (toastWidth - 28)) + 1, 1.f, 5.f);
      float toastHeight = 24 + lines * 19, toastY = float(height) - 145 - toastHeight;
      ui.fill({24, toastY, toastWidth, toastHeight}, hex(0x614f37, .97f), 6);
      ui.wrap(38, toastY + 12, toastWidth - 28, toast, 14, hex(0xf0e4cc));
    }
    if (ui.activations)
      audio.play(Sound::Click, .6f);
    syncPreferences();
    ui.end();
    if (font.dirty) {
      renderer->updateFont(font.atlas, font.atlasSize);
      font.dirty = false;
    }
    for (auto &vertex : ui.vertices) {
      vertex.p.x *= uiScale;
      vertex.p.y *= uiScale;
    }
    for (auto &batch : ui.batches) {
      batch.clip.x *= uiScale;
      batch.clip.y *= uiScale;
      batch.clip.w *= uiScale;
      batch.clip.h *= uiScale;
    }
    auto cameraMatrix = camera();
    updateAudio();
    std::vector<std::pair<float, std::array<float, 4>>> sources;
    std::vector<std::pair<float, FirePlume>> plumes;
    if (world && !menu) {
      for (const auto &[fid, id] : world->activeFires) {
        const auto &fire = world->fires[id];
        auto p = world->facilities[fid].pos;
        if (length(p - cameraEye) < 160 && !fire.contained)
          sources.push_back({length(p - cameraEye), {p.x, p.y + 1.3f, p.z, fire.heat}});
      }
      for (const auto &p : world->firePlumes())
        if (length(p.pos - cameraEye) < 160)
          plumes.push_back({length(p.pos - cameraEye), p});
    }
    std::sort(sources.begin(), sources.end(),
              [](const auto &a, const auto &b) { return a.first < b.first; });
    std::sort(plumes.begin(), plumes.end(),
              [](const auto &a, const auto &b) { return a.first < b.first; });
    std::vector<std::array<float, 4>> lights;
    for (std::size_t n = 0; n < std::min(std::size_t(16), sources.size()); ++n)
      lights.push_back(sources[n].second);
    std::vector<SmokeRenderVolume> volumes;
    std::set<std::pair<Id, int>> visible;
    for (std::size_t n = 0;
         n < std::min(std::size_t(renderer->isSoftware() ? 4 : 16), plumes.size()); ++n) {
      const auto &p = plumes[n].second;
      auto key = std::pair{p.fire, p.floor};
      visible.insert(key);
      auto &cached = smokeMasks[key];
      if (cached.geometry != world->geometryRevision || length(cached.origin - p.pos) > .01f) {
        cached.mask = world->smokeVisibility(p.floor, p.pos);
        cached.origin = p.pos;
        cached.geometry = world->geometryRevision;
      }
      volumes.push_back({{p.pos.x, p.pos.y, p.pos.z, p.density}, cached.mask});
    }
    std::erase_if(smokeMasks, [&](const auto &p) { return !visible.contains(p.first); });
    renderer->setEmergencyLights(std::move(lights), std::move(volumes));
    renderer->draw(scene, ui.vertices, ui.batches, cameraMatrix, cameraEye, capture);
  }
};
int runApplication(int argc, char **argv) {
  bool softwareRequested = false;
  for (int i = 1; i < argc; ++i)
    if (std::string(argv[i]) == "--software")
      softwareRequested = true;
#ifdef __linux__
  if (softwareRequested) {
    const char *icd = "/usr/share/vulkan/icd.d/lvp_icd.json";
    if (!std::filesystem::exists(icd))
      throw std::runtime_error("Install Mesa's lavapipe Vulkan driver for --software");
    setenv("VK_DRIVER_FILES", icd, 1);
    // Avoid a libwayland shutdown failure in this Mesa/GLFW combination.
    if (std::getenv("DISPLAY") && glfwPlatformSupported(GLFW_PLATFORM_X11))
      glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_X11);
  }
#endif
  if (!glfwInit())
    throw std::runtime_error("Cannot initialize desktop window system");
  glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
  int initialWidth = 1440, initialHeight = 900;
  for (int i = 1; i + 1 < argc; ++i) {
    if (std::string(argv[i]) == "--width")
      initialWidth = std::clamp(std::stoi(argv[i + 1]), 1000, 7680);
    if (std::string(argv[i]) == "--height")
      initialHeight = std::clamp(std::stoi(argv[i + 1]), 720, 4320);
  }
  GLFWwindow *window = glfwCreateWindow(initialWidth, initialHeight,
                                        "MEGA DORMITORY — 100,000 Lives", nullptr, nullptr);
  if (!window) {
    glfwTerminate();
    throw std::runtime_error("Cannot create game window");
  }
  glfwSetWindowSizeLimits(window, 1000, 720, GLFW_DONT_CARE, GLFW_DONT_CARE);
  int result = 0;
  try {
    auto paths =
        RuntimePaths::discover(runningExecutable(argv[0]), MEGA_ASSETS, MEGA_SHADERS, MEGA_PROJECT);
    bool automation = false, scriptedReplay = false, sound = true;
    std::filesystem::path customPrefs, customSaves;
    for (int i = 1; i < argc; ++i) {
      std::string arg = argv[i];
      if (arg == "--demo" || arg == "--frames" || arg == "--skin-test" || arg == "--compute-test" ||
          arg.starts_with("--playtest-"))
        automation = true;
      if (arg.starts_with("--playtest-"))
        scriptedReplay = true;
      if (arg == "--no-audio")
        sound = false;
      if (arg == "--preferences-file" && i + 1 < argc)
        customPrefs = argv[++i];
      else if ((arg == "--saves" || arg == "--save-root") && i + 1 < argc)
        customSaves = argv[++i];
    }
    if (customPrefs.empty() && !customSaves.empty())
      customPrefs = customSaves / "settings.json";
    Application app(window, paths, !automation || !customPrefs.empty(), !automation, sound,
                    customPrefs);
    app.acceptLiveInput = !scriptedReplay;
    int frames = 0, maxFrames = 0;
    bool verifyFeedback = false, verifyCustodyControl = false, custodyInteractionVerified = false;
    bool demo = false, computeTest = false, skinTest = false, animate = false, playAutonomy = false,
         playConstruction = false, playVehicles = false, playCompany = false, playSecurity = false,
         playCrowd = false, playQueueFlow = false, playDiscovery = false, playLife = false,
         playRescue = false, playFire = false, playAngled = false, playStorage = false,
         playCrew = false, playEstates = false, playChimney = false, playBodyControl = false,
         playInformation = false, playChoices = false, playHistory = false, playDaily = false,
         playCoord = false, playFamily = false, playSlab = false;
    Id familyChild = none;
    Id familyKitchen = none;
    int familyKitchenStock = 0;
    bool familyCareFinished = false;
    int familyFinished = -1;
    Money familyMoney = 0, familyMotherCash = 0, familyFatherCash = 0;
    double familyDue = 0;
    std::uint64_t familyBirths = 0;
    Id coordRequest = none;
    int coordFinished = -1;
    Vec3 coordPrior{}, coordCourierPrior{};
    float coordMaxStep = 0;
    Money coordMoney = 0, coordCash = 0, coordPatientCash = 0;
    Id dailyWater = none, dailyClosedWater = none, dailyMeal = none, dailySpare = none;
    int dailyFinished = -1;
    Vec3 dailyPrior{};
    float dailyMaxStep = 0;
    Money dailyMoney = 0, dailyCash = 0, dailyOwnerCash = 0;
    Id historyTerminal = none, historyService = none;
    std::uint64_t historyFact = 0;
    std::size_t historyReportMessage = 0;
    int historyStage = 0, historyReadFrame = -1, historyFinish = -1;
    double historyObserved = 0, historyReceived = 0;
    Vec3 historyPrior{};
    float historyMaxStep = 0;
    Money historyMoney = 0, historyCash = 0, historyOwnerCash = 0;
    Id choiceGift = none;
    int choiceFinish = -1;
    Vec3 choicePrior{};
    float choiceMaxStep = 0;
    Money choiceMoney = 0;
    Id informationTerminal = none, informationService = none;
    std::uint64_t informationFact = 0;
    int informationStage = 0, informationFinish = -1;
    Vec3 informationPrior{};
    float informationMaxStep = 0;
    Money informationBalance = 0, informationOwnerBalance = 0;
    Id bodyControlFacility = none;
    Vec3 bodyControlStart{};
    Id chimneySource = none, chimneyTarget = none, chimneyShipment = none;
    int chimneyFinish = -1;
    bool chimneyEvacuated = false;
    Vec3 chimneyPrior{};
    float chimneyMaxStep = 0;
    Id testEstate = none, testInheritance = none, testTenancy = none;
    int estateStage = 0, estateFinish = -1;
    Vec3 estatePrior{};
    float estateMaxStep = 0;
    Id crewJob = none, crewTeam = none, crewContract = none;
    int crewFinish = -1;
    bool crewCaptured = false;
    Vec3 crewPrior{};
    float crewMaxStep = 0;
    Id pantryFacility = none, pantryOrder = none, pantryLease = none;
    int pantryStage = 0, pantryFinish = -1;
    Id lifeSchool = none, lifeGift = none, rescueJail = none, spreadTarget = none, burntItem = none;
    int lifeStage = 0, lifeFinish = -1, rescueStage = 0, rescueFinish = -1, fireFinish = -1;
    bool lifeCapture = false, rescueCapture = false;
    Vec3 lifePrior{};
    float lifeMaxStep = 0;
    Id playCourier = none, playBusiness = none, constructionJob = none, constructionEdit = none;
    constexpr DeckCut replaySlab{70, 76, 47, 53};
    constexpr Vec3 replaySlabCentre{73, 3, 50};
    Money playInvestmentCash = 0, playInvestmentMoney = 0;
    Id capitalCompany = none, capitalOffice = none, capitalOffer = none, capitalOrder = none;
    int capitalStage = 0, capitalFinish = 0;
    Id lawCase = none, lawItem = none, lawJail = none, lawReceipt = none;
    int lawStage = 0, lawFinish = 0;
    int flowFinish = -1, discoveryFinish = -1;
    Id flowWorkplace = none, discoveryCase = none, discoveryBody = none;
    std::vector<std::pair<Id, Vec3>> flowCohort;
    Vec3 flowPrior{};
    float flowLargestStep = 0;
    int flowCleared = 0;
    bool lawEscortCaptured = false;
    float crowdCameraStep = 0, crowdBodyDrift = 0;
    Vec3 crowdCameraPrevious{};
    int vehicleStage = 0, vehicleFinishFrame = 0;
    bool rampCaptured = false, liftCaptured = false;
    int constructionStage = 0, constructionFinishedFrame = 0;
    int playStage = 0, playHandoverFrame = 0;
    std::string panel, browserImport;
    float demoYaw = 0, demoPitch = 0, demoScroll = 0;
    bool demoLook = false;
    float fixedStep = 0;
    std::filesystem::path capture;
    for (int i = 1; i < argc; ++i) {
      std::string arg = argv[i];
      auto value = [&]() {
        if (i + 1 >= argc)
          throw std::runtime_error("Missing argument value");
        return std::string(argv[++i]);
      };
      if (arg == "--verify-feedback")
        verifyFeedback = true;
      else if (arg == "--preferences-file") {
        (void)value();
      } else if (arg == "--playtest-estates") {
        playEstates = demo = animate = true;
        panel = "estate-play";
        app.config.population = 80;
        app.config.floors = 20;
        app.config.mode = Mode::Cheat;
        app.config.accidentRate = 0;
      } else if (arg == "--playtest-chimney") {
        playChimney = demo = animate = true;
        panel = "chimney";
        app.config.population = 80;
        app.config.floors = 20;
        app.config.mode = Mode::Cheat;
        app.config.accidentRate = 0;
      } else if (arg == "--playtest-crew") {
        playCrew = demo = animate = true;
        panel = "crew-play";
        app.config.population = 80;
        app.config.floors = 20;
        app.config.mode = Mode::Cheat;
        app.config.accidentRate = 0;
      } else if (arg == "--playtest-storage") {
        playStorage = demo = animate = true;
        panel = "storage-play";
        app.config.population = 80;
        app.config.floors = 20;
        app.config.mode = Mode::Cheat;
        app.config.accidentRate = 0;
      } else if (arg == "--playtest-daily-life" || arg == "--playtest-rescue" ||
                 arg == "--playtest-fire-spread") {
        playLife = arg == "--playtest-daily-life";
        playRescue = arg == "--playtest-rescue";
        playFire = arg == "--playtest-fire-spread";
        demo = animate = true;
        panel = playLife ? "daily-life" : playRescue ? "prison-rescue" : "spreading-fire";
        app.config.population = 80;
        app.config.floors = 20;
        app.config.mode = Mode::Cheat;
        app.config.accidentRate = 0;
      } else if (arg == "--playtest-slab-work") {
        playSlab = playConstruction = demo = animate = true;
        panel = "construction";
        app.config.population = 80;
        app.config.floors = 6;
        app.config.mode = Mode::Cheat;
        app.config.accidentRate = 0;
      } else if (arg == "--playtest-angled-construction") {
        playAngled = playConstruction = demo = animate = true;
        panel = "construction";
        app.config.population = 600;
        app.config.floors = 20;
        app.config.mode = Mode::Cheat;
        app.config.accidentRate = 0;
      } else if (arg == "--playtest-autonomy") {
        playAutonomy = demo = animate = true;
        panel = "autonomy";
        app.config.population = 600;
        app.config.floors = 20;
      } else if (arg == "--playtest-construction") {
        playConstruction = demo = animate = true;
        panel = "construction";
        app.config.population = 600;
        app.config.floors = 20;
        app.config.mode = Mode::Cheat;
        app.config.accidentRate = 0;
      } else if (arg == "--playtest-queue-flow") {
        playQueueFlow = demo = animate = true;
        panel = "queue-flow";
      } else if (arg == "--playtest-body-discovery") {
        playDiscovery = demo = animate = true;
        panel = "body-discovery";
        app.config.population = 200;
        app.config.floors = 20;
        app.config.mode = Mode::Cheat;
        app.config.accidentRate = 0;
      } else if (arg == "--playtest-family-lifecycle") {
        playFamily = demo = animate = true;
        panel = "family-lifecycle";
        app.config.population = 40;
        app.config.floors = 20;
        app.config.mode = Mode::Cheat;
        app.config.accidentRate = 0;
        app.config.fertility = 0;
      } else if (arg == "--playtest-household-care") {
        playCoord = demo = animate = true;
        panel = "household-care";
        app.config.population = 40;
        app.config.floors = 20;
        app.config.mode = Mode::Cheat;
        app.config.accidentRate = 0;
      } else if (arg == "--playtest-daily-plan") {
        playDaily = demo = animate = true;
        panel = "daily-plan";
        app.config.population = 40;
        app.config.floors = 20;
        app.config.mode = Mode::Cheat;
        app.config.accidentRate = 0;
      } else if (arg == "--playtest-social-history") {
        playHistory = demo = animate = true;
        panel = "history-play";
        app.config.population = 40;
        app.config.floors = 20;
        app.config.mode = Mode::Cheat;
        app.config.accidentRate = 0;
      } else if (arg == "--playtest-decisions") {
        playChoices = demo = animate = true;
        panel = "choices-play";
        app.config.population = 40;
        app.config.floors = 20;
        app.config.mode = Mode::Cheat;
        app.config.accidentRate = 0;
      } else if (arg == "--playtest-information") {
        playInformation = demo = animate = true;
        panel = "information-play";
        app.config.population = 40;
        app.config.floors = 20;
        app.config.mode = Mode::Cheat;
        app.config.accidentRate = 0;
      } else if (arg == "--playtest-body-control") {
        playBodyControl = demo = animate = true;
        panel = "body-control";
        app.config.population = 40;
        app.config.floors = 20;
        app.config.mode = Mode::Cheat;
        app.config.accidentRate = 0;
      } else if (arg == "--playtest-crowd") {
        playCrowd = demo = animate = true;
        panel = "crowd-play";
        app.config.population = 40;
        app.config.floors = 20;
        app.config.mode = Mode::Cheat;
        app.config.accidentRate = 0;
      } else if (arg == "--playtest-security") {
        playSecurity = demo = animate = true;
        panel = "security-play";
        app.config.population = 200;
        app.config.floors = 20;
        app.config.mode = Mode::Cheat;
        app.config.accidentRate = 0;
      } else if (arg == "--playtest-company") {
        playCompany = demo = animate = true;
        panel = "capital-play";
        app.config.population = 600;
        app.config.floors = 20;
        app.config.mode = Mode::Cheat;
        app.config.accidentRate = 0;
      } else if (arg == "--playtest-vehicles") {
        playVehicles = demo = animate = true;
        panel = "traffic";
        app.config.population = 600;
        app.config.floors = 20;
        app.config.mode = Mode::Cheat;
        app.config.accidentRate = 0;
      } else if (arg == "--demo")
        demo = true;
      else if (arg == "--animate")
        animate = true;
      else if (arg == "--verify-custody-control")
        verifyCustodyControl = true;
      else if (arg == "--frames")
        maxFrames = std::stoi(value());
      else if (arg == "--fixed-step")
        fixedStep = std::clamp(std::stof(value()), .001f, .05f);
      else if (arg == "--menu-scroll")
        demoScroll = std::max(0.f, std::stof(value()));
      else if (arg == "--look-yaw") {
        demoYaw = std::stof(value());
        demoLook = true;
      } else if (arg == "--look-pitch") {
        demoPitch = std::stof(value());
        demoLook = true;
      } else if (arg == "--capture")
        capture = value();
      else if (arg == "--lang")
        app.locale.language = value();
      else if (arg == "--floor-width") {
        app.floorWidth = value();
        app.config.floorWidth = std::stoi(app.floorWidth);
      } else if (arg == "--floor-depth") {
        app.floorDepth = value();
        app.config.floorDepth = std::stoi(app.floorDepth);
      } else if (arg == "--lobby-width") {
        app.lobbyWidth = value();
        app.config.lobbyWidth = std::stoi(app.lobbyWidth);
      } else if (arg == "--lobby-depth") {
        app.lobbyDepth = value();
        app.config.lobbyDepth = std::stoi(app.lobbyDepth);
      } else if (arg == "--population") {
        app.config.population = std::stoi(value());
        app.population = std::to_string(app.config.population);
      } else if (arg == "--floors") {
        app.config.floors = std::stoi(value());
        app.floors = std::to_string(app.config.floors);
      } else if (arg == "--panel")
        panel = value();
      else if (arg == "--import-browser")
        browserImport = value();
      else if (arg == "--saves" || arg == "--save-root")
        app.saveRoot = value();
      else if (arg == "--width" || arg == "--height") {
        (void)value();
      } else if (arg == "--compute-test")
        computeTest = true;
      else if (arg == "--skin-test")
        skinTest = true;
      else if (arg == "--cpu-skinning")
        app.gpuSkinning = false;
      else if (arg == "--skin-budget")
        app.renderer->skinVertexBudget = std::stoull(value());
    }
    if (playBodyControl) {
      if (!browserImport.empty())
        throw std::runtime_error("Body control regression uses an isolated generated world");
      if (maxFrames == 0)
        maxFrames = 180;
      if (fixedStep == 0)
        fixedStep = 1.f / 30;
    }
    if (playAutonomy || playConstruction || playVehicles || playCompany || playSecurity ||
        playCrowd || playQueueFlow || playDiscovery || playLife || playRescue || playFire ||
        playStorage || playCrew || playEstates || playChimney || playInformation || playChoices ||
        playHistory || playDaily || playCoord || playFamily) {
      std::cout << std::unitbuf;
      if (!browserImport.empty())
        throw std::runtime_error("Playtests use an isolated generated world");
      if (maxFrames == 0)
        maxFrames = playVehicles                   ? 7200
                    : playAngled || playSlab       ? 4800
                    : playCompany || playSecurity  ? 3000
                    : playCrew ? 3400
                    : playConstruction ? 2400
                                                   : 1200;
      if (fixedStep == 0)
        fixedStep = 1.f / 30;
    }
    if (!browserImport.empty()) {
      app.setWorld(World::importBrowser(browserImport));
      app.importOpen = app.importSummary = true;
      app.helpOpen = false;
      app.paused = true;
    }
    if (demo && browserImport.empty()) {
      app.setWorld(playQueueFlow ? World::load(std::filesystem::path(MEGA_PROJECT) /
                                               "tests/fixtures/common-exit.fixture")
                                 : World::generate(app.config));
      app.paused = true;
      app.helpOpen = panel == "help";
      app.drawerOpen = panel == "work" || panel == "facilities" || panel == "housing" ||
                       panel == "manager" || panel == "settings" || panel == "life";
      app.drawerSlide = app.drawerOpen ? 1.f : 0.f;
      if (panel == "settings")
        app.tab = 6;
      if (panel == "family-lifecycle") {
        auto &w = *app.world;
        while (!w.events.empty())
          w.events.pop();
        w.time = 10 * 3600;
        for (auto &r : w.residents) {
          w.clockOut(r.id);
          w.leaveQueue(r.id);
          r.route.clear();
          ++r.routeVersion;
          r.automatic = false;
          r.activity = Activity::Idle;
          r.task = TaskKind::None;
          r.role = Role::Unemployed;
          r.jobSite = r.employer = none;
          r.age = 30;
          w.lives.at(r.id).born = w.time - r.age * 31536000.;
          r.aggression = 0;
          r.hunger = r.thirst = r.bladder = .1f;
          r.health = 100;
          r.hygiene = r.energy = r.happiness = 1;
          r.needsAt = w.time;
          r.pos = {150 + r.id * 2.f, 0, 150};
        }
         w.crowd.clear();
         w.residents[0].sex = 0;
         w.residents[1].sex = 1;
         familyKitchen = w.nearestAt({0, 0, 0}, FacilityKind::Food);
         auto &kitchen = w.facilities.at(familyKitchen);
         kitchen.opensAt = 0;
         kitchen.openHours = 24;
         kitchen.open = kitchen.publicAccess = true;
         kitchen.stock = familyKitchenStock = 10;
         kitchen.staffNeeded = 1;
         w.chooseJob(2, kitchen.staffRole, familyKitchen);
         auto &cook = w.residents[2];
         cook.routine.shiftStart = 0;
         cook.routine.shiftHours = 24;
         cook.routine.daysOff = 0;
         cook.pos = kitchen.pos + Vec3{0, 0, -1.6f};
         w.clockIn(2);
         if (!w.operational(familyKitchen))
           throw std::runtime_error("Family replay has no cook on duty");
         Vec3 meeting = w.accessible(w.serviceApproach(familyKitchen) + Vec3{0, 0, 8});
         w.residents[0].pos = meeting;
         w.residents[1].pos = w.accessible(meeting + Vec3{1.1f, 0, 0});
        w.relationships[1] = {0, 1, .8f, -3600, 0};
        w.proposePartnership(0, 1);
        if (w.lives.at(0).partner != none || w.lives.at(1).proposedBy != 0)
          throw std::runtime_error("Family replay accepted a manual resident without consent");
        w.acceptPartnership(1);
        if (w.lives.at(0).partner != 1 || w.lives.at(1).partner != 0)
          throw std::runtime_error("Family replay failed reciprocal consenting partnership");
        w.setFamilyPlanning(0, true);
        w.setFamilyPlanning(1, true);
        // A retained near-term pregnancy, as in the migrated browser scenario.
        // The normal lifecycle event must create the child; no scripted birth or care.
        familyDue = w.time + 120;
        w.lives.at(0).pregnantUntil = familyDue;
        w.lives.at(0).pregnancyFather = 1;
        w.ensureLifecycleTick();
        familyMoney = w.internalMoney();
        familyMotherCash = w.accounts[w.residents[0].account].balance;
        familyFatherCash = w.accounts[w.residents[1].account].balance;
        familyBirths = w.births;
        app.selected = 0;
        app.setFirstPerson(false);
        app.currentFloor = 0;
        app.cameraFocus = w.position(0);
        app.distance = 20;
        app.pitch = .45f;
        app.observerHeight = 0;
        app.drawerOpen = app.householdOpen = true;
        app.drawerSlide = 1;
        app.tab = 0;
        demoScroll = 850;
        w.validate();
        std::cout << "FAMILY PLAYTEST: real nearby proposal and manual acceptance; retained "
                     "near-term pregnancy awaits its scheduled lifecycle event\n";
      } else if (panel == "household-care") {
        app.acceptLiveInput = false;
        auto &w = *app.world;
        while (!w.events.empty())
          w.events.pop();
        w.time = 10 * 3600;
        for (auto &r : w.residents) {
          w.clockOut(r.id);
          w.leaveQueue(r.id);
          r.route.clear();
          ++r.routeVersion;
          r.automatic = false;
          r.activity = Activity::Idle;
          r.task = TaskKind::None;
          r.role = Role::Unemployed;
          r.jobSite = r.employer = none;
          r.age = 30;
          w.lives[r.id].born = w.time - r.age * 31536000.;
          r.aggression = 0;
          r.personality.generosity = 1;
          r.hunger = r.thirst = r.bladder = .1f;
          r.health = 100;
          r.hygiene = r.energy = r.happiness = 1;
          r.personalWaste = 0;
          r.needsAt = w.time;
          r.pos = {150 + r.id * 2.f, 0, 150};
          if (r.outfit != none)
            w.items[r.outfit].cleanliness = 1;
        }
        Id shop = none;
        for (auto &f : w.facilities) {
          f.employees.clear();
          f.queue.clear();
          f.serving.clear();
          f.opensAt = 0;
          f.openHours = 24;
          f.staffNeeded = 0;
          if (f.kind == FacilityKind::Shop && f.floor == 0 && shop == none) {
            shop = f.id;
            f.pos = {100, 0, 106};
            f.owner = w.dormAccount;
            f.stock = 100;
            f.open = f.publicAccess = true;
          }
        }
        if (shop == none)
          throw std::runtime_error("Household replay needs an actual shop");
        w.invalidateGeometry(0);
        w.crowd.clear();
        for (Id id : {0, 1}) {
          auto &r = w.residents[id];
          r.pos = {100 + float(id), 0, 100};
          for (Id item : r.items)
            if (w.items[item].kind == ItemKind::Medicine)
              w.items[item].carrier = none;
          std::erase_if(r.items, [&](Id item) { return w.items[item].carrier != id; });
          if (!w.hasDevice(id)) {
            Item i;
            i.id = Id(w.items.size());
            i.kind = ItemKind::Phone;
            i.owner = r.account;
            i.carrier = id;
            i.pos = r.pos;
            w.items.push_back(i);
            r.items.push_back(i.id);
          }
        }
        w.relationships[1] = {0, 1, .8f, -3600, 0};
        auto group = w.createHousehold(0);
        w.inviteHousehold(0, 1);
        w.acceptHousehold(1, group);
        w.facilities[shop].staffNeeded = 1;
        for (auto pair : {std::pair{3, Role::Vendor}, std::pair{2, Role::Courier}}) {
          Id id = pair.first;
          w.chooseJob(id, pair.second, shop);
          auto &r = w.residents[id];
          r.routine.shiftStart = 0;
          r.routine.shiftHours = 24;
          r.routine.daysOff = 0;
          r.pos = w.accessible(w.facilities[shop].pos + Vec3{id == 3 ? -1.6f : 2.5f, 0, -1.6f});
          r.route.clear();
          r.activity = Activity::Idle;
          r.task = TaskKind::None;
          r.automatic = true;
          if (id == 3)
            w.clockIn(id);
        }
        w.facilities[shop].staffNeeded = 1;
        auto &patient = w.residents[1];
        patient.pos = {110, 0, 112};
        patient.health = 50;
        coordRequest = w.requestHouseholdSupply(1, ItemKind::Medicine);
        auto &helper = w.residents[0];
        helper.automatic = true;
        auto &plan = w.residentPlans[0];
        plan.nextShopping = plan.nextCareer = plan.nextBusiness = plan.nextListing = w.time + 86400;
        coordMoney = w.internalMoney();
        coordCash = w.accounts[helper.account].balance;
        coordPatientCash = w.accounts[patient.account].balance;
        coordPrior = helper.pos;
        coordCourierPrior = w.position(2);
        w.schedule(w.time + .01, EventKind::Decide, 0);
        app.setFirstPerson(false);
        app.selected = 0;
        app.currentFloor = 0;
        app.cameraFocus = helper.pos;
        app.distance = 20;
        app.pitch = .45f;
        app.observerHeight = 0;
        app.drawerOpen = true;
        app.drawerSlide = 1;
        app.tab = 0;
        app.householdOpen = true;
        demoScroll = 1500;
        std::cout << "COORD PLAYTEST: actual household request; autonomous helper, working vendor "
                     "and physical courier\n";
      } else if (panel == "daily-plan") {
        app.acceptLiveInput = false;
        auto &w = *app.world;
        while (!w.events.empty())
          w.events.pop();
        w.time = 20 * 3600 + 54 * 60;
        for (auto &r : w.residents) {
          w.clockOut(r.id);
          w.leaveQueue(r.id);
          r.automatic = false;
          r.activity = Activity::Idle;
          r.route.clear();
          r.task = TaskKind::None;
          r.role = Role::Unemployed;
          r.jobSite = r.employer = none;
          r.hunger = r.thirst = .1f;
          r.bladder = 0;
          r.energy = r.hygiene = r.happiness = 1;
          r.health = 100;
          r.personalWaste = 0;
          r.needsAt = w.time;
          r.pos = {150 + r.id * 2.f, 0, 150};
        }
        for (auto &f : w.facilities) {
          f.queue.clear();
          f.serving.clear();
          f.staffNeeded = 0;
          f.opensAt = 0;
          f.openHours = 24;
          if (f.kind == FacilityKind::Water && f.floor <= 2) {
            if (f.floor == 0 && dailyWater == none) {
              dailyWater = f.id;
              f.pos = {100, 0, 106};
              f.stock = 100;
              f.price = 30;
              f.owner = w.dormAccount;
              f.publicAccess = f.open = true;
            } else if (dailyClosedWater == none) {
              dailyClosedWater = f.id;
              f.pos = {100, f.floor * 3.f, 122};
              f.stock = 100;
              f.price = 30;
              f.publicAccess = f.open = true;
            } else {
              f.open = false;
            }
          }
        }
        if (dailyWater == none || dailyClosedWater == none)
          throw std::runtime_error("Daily scenario needs two nearby water stations");
        w.invalidateGeometry(w.facilities[dailyClosedWater].floor);
        w.invalidateGeometry(0);
        w.crowd.clear();
        auto &r = w.residents[0];
        r.pos = {100, 0, 114};
        r.hunger = .65f;
        r.thirst = .9f;
        r.automatic = true;
        r.routine.sleepStart = 23;
        r.routine.sleepHours = 8;
        for (Id item : r.items)
          if (item != r.outfit)
            w.items[item].carrier = none;
        std::erase_if(r.items, [&](Id item) { return w.items[item].carrier != 0; });
        if (r.outfit != none)
          w.items[r.outfit].cleanliness = .1f;
        for (auto kind : {ItemKind::Food, ItemKind::Clothes}) {
          Item i;
          i.id = Id(w.items.size());
          i.kind = kind;
          i.owner = r.account;
          i.carrier = 0;
          i.pos = r.pos;
          i.cleanliness = 1;
          w.items.push_back(i);
          r.items.push_back(i.id);
          if (kind == ItemKind::Food)
            dailyMeal = i.id;
          else
            dailySpare = i.id;
        }
        auto &plan = w.residentPlans[0];
        plan.nextShopping = plan.nextCareer = plan.nextBusiness = plan.nextListing = w.time + 86400;
        dailyMoney = w.internalMoney();
        dailyCash = w.accounts[r.account].balance;
        dailyOwnerCash = w.accounts[w.operatingAccount(dailyWater)].balance;
        dailyPrior = r.pos;
        if (demoScroll == 0)
          demoScroll = 700;
        w.travel(0, w.facilities[dailyClosedWater].pos, TaskKind::Service, dailyClosedWater);
        w.facilities[dailyClosedWater].stock = 0;
        w.decide(0);
        if (r.target != dailyWater || w.residentPlans[0].lastChange != PlanChange::NoStock)
          throw std::runtime_error("Daily plan did not redirect from empty water stock");
        app.selected = 0;
        app.currentFloor = 0;
        app.setFirstPerson(false);
        app.cameraFocus = r.pos;
        app.distance = 15;
        app.observerHeight = 0;
        app.pitch = .45f;
        app.drawerOpen = true;
        app.drawerSlide = 1;
        app.tab = 0;
        app.householdOpen = true;
        std::cout << "DAILY PLAN PLAYTEST: owned meal, clean spare, actual drinking-water trip and "
                     "queue/payment\n";
      } else if (panel == "body-control") {
        auto &w = *app.world;
        while (!w.events.empty())
          w.events.pop();
        for (auto &r : w.residents) {
          w.clockOut(r.id);
          w.leaveQueue(r.id);
          r.pos = w.position(r.id);
          r.route.clear();
          r.task = TaskKind::None;
          r.automatic = false;
          r.activity = Activity::Idle;
        }
        w.crowd.clear();
        bodyControlFacility = w.nearestAt({0, 0, 0}, FacilityKind::Water);
        auto &f = w.facilities[bodyControlFacility];
        f.pos = w.layout(0).entrance() + Vec3{1, 0, 0};
        f.stock = 0;
        f.staffNeeded = 0;
        f.opensAt = 0;
        f.openHours = 24;
        f.publicAccess = true;
        f.autoRestock = false;
        w.invalidateGeometry(0);
        w.residents[0].pos = w.layout(0).entrance();
        w.joinQueue(0, f.id);
        auto &r = w.residents[0];
        r.pos = w.position(0);
        r.route.clear();
        ++r.routeVersion;
        r.activity = Activity::Idle;
        bodyControlStart = w.position(0);
        w.validate();
        app.selected = 0;
        app.setFirstPerson(true);
        app.drawerOpen = false;
        app.currentFloor = 0;
        std::cout << "BODY CONTROL PLAYTEST: live first-person idle frame with a valid pending "
                     "service reservation\n";
      } else if (panel == "social") {
        auto &w = *app.world;
        while (!w.events.empty())
          w.events.pop();
        for (auto &r : w.residents) {
          w.clockOut(r.id);
          w.leaveQueue(r.id);
          r.route.clear();
          r.task = TaskKind::None;
          r.automatic = false;
          r.activity = Activity::Idle;
          r.pos = {100 + r.id * 3.f, 0, 100};
          r.aggression = 0;
        }
        w.crowd.clear();
        w.residents[1].pos = {100, 0, 101.1f};
        w.talk(0, 1, 0);
        w.time += 301;
        w.attack(0, 1);
        w.surrender(1);
        w.time += 301;
        w.talk(0, 1, 4);
        w.validate();
        if (w.relationshipHistory(1, 0).size() != 3 || w.trust(1, 0) >= -.35f ||
            !w.relationshipHistory(2, 0).empty())
          throw std::runtime_error("Social display fixture lost actual encounter history");
        app.selected = 1;
        app.setFirstPerson(false);
        app.tab = 0;
        app.drawerOpen = true;
        app.drawerSlide = 1;
        app.currentFloor = 0;
        app.cameraFocus = w.position(1);
        app.distance = 8;
        app.pitch = .3f;
        app.orbit = .6f;
        std::cout << "SOCIAL DISPLAY PASS: actual greeting, assault and apology; directional "
                     "grievance and private history\n";
      } else if (panel == "estate-play") {
        auto &w = *app.world;
        while (!w.events.empty())
          w.events.pop();
        for (auto &r : w.residents) {
          w.clockOut(r.id);
          w.leaveQueue(r.id);
          r.pos = w.position(r.id);
          r.route.clear();
          ++r.routeVersion;
          r.automatic = false;
          r.task = TaskKind::None;
          r.activity = Activity::Idle;
          r.role = Role::Unemployed;
          r.jobSite = r.employer = none;
          r.age = 30;
          w.lives[r.id].born = w.time - r.age * 31536000.;
          r.hunger = r.thirst = r.bladder = .1f;
          r.health = 100;
          r.energy = r.hygiene = 1;
        }
        w.crowd.clear();
        w.player = 2;
        w.residents[0].pos = w.accessible({70, 0, 100});
        w.residents[2].pos = w.accessible({79, 0, 100});
        testInheritance = w.residents[0].items.front();
        testTenancy = w.residentHomes[3];
        w.pay(0, w.residents[0].account, 5000000, "playtest-estate-capital");
        w.housing[testTenancy].listed = true;
        w.buyHome(0, testTenancy);
        w.nominatePersonalHeir(0, 2);
        w.kill(0);
        testEstate = Id(w.estates.size() - 1);
        // Start from a reviewed estate fixture. The rule suite separately enforces the one-day
        // wait.
        w.time = w.estates[testEstate].reviewAt;
        while (!w.events.empty())
          w.events.pop();
        w.nextPhysicsAt = w.nextVehicleAt = -1;
        for (auto &r : w.residents)
          r.needsAt = w.time;
        estatePrior = w.position(2);
        app.selected = 2;
        app.estateScreen = true;
        app.drawerOpen = true;
        app.drawerSlide = 1;
        app.tab = 0;
        app.setFirstPerson(false);
        app.cameraFocus = w.position(0);
        app.currentFloor = 0;
        app.distance = 10;
        app.pitch = .3f;
        app.orbit = .6f;
        std::cout << "ESTATE PLAYTEST: reviewed estate fixture; real cash and tenanted title, "
                     "belongings remain at body\n";
      } else if (panel == "crew-play") {
        auto &w = *app.world;
        for (auto &r : w.residents) {
          w.clockOut(r.id);
          w.leaveQueue(r.id);
          r.automatic = false;
          r.pos = w.position(r.id);
          r.route.clear();
          ++r.routeVersion;
          r.activity = Activity::Idle;
          r.task = TaskKind::None;
          r.role = Role::Unemployed;
          r.jobSite = r.employer = none;
          r.hunger = r.thirst = r.bladder = .1f;
          r.energy = r.hygiene = 1;
          r.needsAt = w.time;
          r.age = 30;
          w.lives[r.id].born = w.time - r.age * 31536000.;
        }
        w.crowd.clear();
        w.pay(0, w.residents[0].account, 1000000, "playtest-capital");
        constexpr Vec3 site{70, 0, 160};
        auto quote = w.surveyFacility(0, FacilityKind::Toilet, 0, site, 1);
        if (!capture.empty()) {
          app.facilityDraft = Application::FacilityDraft{0, none, FacilityKind::Toilet, 0, 1, site,
                                                         quote};
          app.currentFloor = 0;
          app.drawerOpen = true;
          app.drawerSlide = 1;
          app.tab = 4;
          app.setFirstPerson(false);
          app.cameraFocus = site;
          app.distance = 22;
          app.pitch = .5f;
          app.frame(0, capture.parent_path() / (capture.stem().string() + "-quote.ppm"));
          app.facilityDraft.reset();
          app.housingDraft = Application::HousingDraft{0, HousingWorkKind::BuildBed, 0,
                                                       w.surveyBed(0, 0, site)};
          app.frame(0, capture.parent_path() / (capture.stem().string() + "-bed-quote.ppm"));
          app.housingDraft.reset();
        }
        crewJob = w.commissionFacility(0, FacilityKind::Toilet, 0, site, 1, none, &quote);
        auto &job = w.projects[crewJob];
        if (w.operational(job.facility) || w.facilities[job.facility].owner != quote.payer ||
            quote.payer != w.residents[0].account)
          throw std::runtime_error("Unfinished facility is usable or title was not reserved for its payer");
        for (Id worker : {2, 3, 4}) {
          w.chooseJob(worker, worker == 4 ? Role::Repairer : Role::Builder, job.source);
          auto &r = w.residents[worker];
          r.automatic = true;
          r.routine.shiftStart = 0;
          r.routine.shiftHours = 24;
          r.routine.daysOff = 0;
          r.routine.sleepStart = 22;
          r.routine.sleepHours = 8;
          r.pos = w.accessible(w.facilities[job.source].pos + Vec3{float(worker) * 2, 0, 6});
        }
        crewTeam = w.createConstructionTeam(2, job.source, 2);
        w.recruitConstructionWorker(2, crewTeam, 3);
        crewContract = w.assignCrewContract(2, crewTeam, CrewContractKind::Facility, crewJob);
        w.residents[3].automatic = false;
        if (!capture.empty()) {
          w.player = 2;
          app.drawerOpen = true;
          app.drawerSlide = 1;
          app.tab = 2;
          app.scrollOffset = 0;
          app.frame(0, capture.parent_path() / (capture.stem().string() + "-foreman.ppm"));
          w.player = 3;
          app.frame(0, capture.parent_path() / (capture.stem().string() + "-helper.ppm"));
          w.player = 0;
        }
        w.travel(3, w.crewContractDestination(3, crewContract), TaskKind::CrewWork, crewContract);
        for (Id worker : {2, 3, 4})
          w.schedule(w.time + 1, EventKind::Decide, worker);
        crewPrior = w.position(3);
        app.setFirstPerson(false);
        app.drawerOpen = false;
        app.phone = false;
        app.selected = 3;
        app.cameraFocus = crewPrior;
        app.currentFloor = int(crewPrior.y / 3);
        app.distance = 11;
        app.pitch = .3f;
        app.orbit = .6f;
        std::cout << "CREW PLAYTEST: planner funded a closed site; foreman takes contract and "
                     "manual helper walks to assigned position\n";
      } else if (panel == "history-play") {
        if (Application::historySearchKey(" ÉTHAN ÈVE Chloé ") != "ethan eve chloe" ||
            Application::historySearchKey("Œuvre") != "oeuvre" ||
            Application::historySearchKey("陈明") != "陈明")
          throw std::runtime_error("Localized history search normalization failed");
        auto &w = *app.world;
        while (!w.events.empty())
          w.events.pop();
        for (auto &r : w.residents) {
          w.clockOut(r.id);
          w.leaveQueue(r.id);
          r.automatic = false;
          r.route.clear();
          ++r.routeVersion;
          r.task = TaskKind::None;
          r.activity = Activity::Idle;
          r.role = Role::Unemployed;
          r.jobSite = r.employer = none;
          r.pos = {180.f + r.id, 0, 180};
          r.age = 30;
          w.lives[r.id].born = w.time - r.age * 31536000.;
          r.personality = {};
          r.aggression = 0;
          r.interests.fill(.5f);
          r.hunger = r.thirst = r.bladder = .1f;
          r.energy = r.hygiene = 1;
          r.needsAt = w.time;
        }
        w.crowd.clear();
        w.residents[0].pos = {100, 0, 100};
        w.residents[0].hunger = .8f;
        w.residents[1].pos = {100, 0, 101};
        w.residents[1].personality.generosity = 0;
        w.residents[1].automatic = true;
        for (int n = 0; n < 2; ++n) {
          Item i;
          i.id = Id(w.items.size());
          i.kind = ItemKind::Food;
          i.owner = w.residents[1].account;
          i.carrier = 1;
          i.pos = w.position(1);
          w.items.push_back(i);
          w.residents[1].items.push_back(i.id);
        }
        if (w.talk(0, 1, 5) != "choice.selfish")
          throw std::runtime_error("History fixture did not begin with a real aid refusal");
        for (int n = 0; n < 18; ++n) {
          w.advance(301);
          w.talk(0, 1, 1);
          w.exchangeInformation(0, 1);
          if (n < 12)
            w.sendMessage(1, 0, app.t("history.sample") + " " + std::to_string(n + 1));
        }
        w.advance(301);
        if (w.talk(0, 1, 5) != "talk.meal_shared" || w.relationshipHistory(0, 1).size() != 16)
          throw std::runtime_error("Real friendship failed to change a later aid decision");
        w.readMessages(0);
        for (auto &f : w.facilities)
          if (f.floor == 0) {
            if (f.kind == FacilityKind::Water && historyService == none) {
              historyService = f.id;
              f.pos = {100, 0, 106};
            } else if (f.kind == FacilityKind::Terminal && historyTerminal == none) {
              historyTerminal = f.id;
              f.pos = {110, 0, 110};
              f.owner = w.dormAccount;
              f.price = 20;
            } else
              continue;
            f.open = f.publicAccess = true;
            f.staffNeeded = 0;
            f.opensAt = 0;
            f.openHours = 24;
          }
        if (historyService == none || historyTerminal == none)
          throw std::runtime_error("History scenario needs real services and public terminal");
        w.invalidateGeometry(0);
        w.residents[3].pos = {150, 57, 150};
        w.residents[3].activity = Activity::Sleeping;
        w.residents[2].pos = w.position(3) + Vec3{0, 0, .8f};
        Item stolen;
        stolen.id = Id(w.items.size());
        stolen.kind = ItemKind::Phone;
        stolen.owner = w.residents[3].account;
        stolen.carrier = 3;
        stolen.pos = w.position(3);
        w.items.push_back(stolen);
        w.residents[3].items.push_back(stolen.id);
        w.stealItem(2, 3, stolen.id);
        auto hidden = w.knownContacts(3);
        if (std::find(hidden.begin(), hidden.end(), Id(2)) != hidden.end())
          throw std::runtime_error("Unseen thief appeared in victim's history browser");
        auto &recipient = w.residents[4];
        recipient.pos = {110, 0, 116};
        for (Id id : recipient.items)
          if (w.items[id].kind == ItemKind::Phone || w.items[id].kind == ItemKind::Laptop) {
            w.items[id].carrier = none;
            w.items[id].pos = recipient.pos;
          }
        std::erase_if(recipient.items, [&](Id id) { return w.items[id].carrier != 4; });
        recipient.terminal = none;
        recipient.terminalUntil = 0;
        historyFact = w.observeInformation(0, InformationKind::Service, historyService);
        historyObserved = w.knownInformation(0, historyFact).observedAt;
        w.shareInformation(0, 1, historyFact);
        historyReportMessage = w.messages.size();
        w.shareInformation(1, 4, historyFact, true);
        int notices = 0;
        for (const auto &f : w.facilities)
          if (f.publicAccess && notices < 25) {
            auto fact = w.observeInformation(0, InformationKind::Work, f.id);
            w.shareInformation(0, 4, fact, true);
            ++notices;
          }
        if (notices != 25 || !w.messageHistory(4).empty() || !w.knownContacts(4).empty())
          throw std::runtime_error("Undelivered inbox metadata leaked before real device access");
        historyMoney = w.internalMoney();
        historyCash = w.accounts[recipient.account].balance;
        historyOwnerCash = w.accounts[w.operatingAccount(historyTerminal)].balance;
        w.travel(4, w.accessible(w.facilities[historyTerminal].pos + Vec3{0, 0, 1.6f}),
                 TaskKind::None, none);
        historyPrior = w.position(4);
        app.setFirstPerson(false);
        app.selected = 0;
        w.residents[0].automatic = false;
        app.currentFloor = 0;
        app.cameraFocus = recipient.pos;
        app.distance = 14;
        app.observerHeight = 0;
        app.pitch = .5f;
        app.openHistory(1);
        app.drawerOpen = true;
        app.drawerSlide = 1;
        app.tab = 0;
        std::cout << "HISTORY PLAYTEST: real refusal/friendship/aid, unseen crime, pending relay "
                     "and walking to paid computer\n";
      } else if (panel == "choices-play") {
        auto &w = *app.world;
        while (!w.events.empty())
          w.events.pop();
        for (auto &r : w.residents) {
          w.clockOut(r.id);
          w.leaveQueue(r.id);
          r.automatic = false;
          r.route.clear();
          ++r.routeVersion;
          r.task = TaskKind::None;
          r.activity = Activity::Idle;
          r.role = Role::Unemployed;
          r.jobSite = r.employer = none;
          r.pos = {150 + r.id * 2.f, 0, 150};
          r.age = 30;
          w.lives[r.id].born = w.time - r.age * 31536000.;
          r.personality = {};
          r.aggression = 0;
          r.hunger = r.thirst = r.bladder = .1f;
          r.energy = r.hygiene = 1;
          r.needsAt = w.time;
        }
        w.crowd.clear();
        w.residents[0].pos = {100, 0, 112};
        w.residents[1].pos = {100, 0, 100};
        w.residents[1].hunger = .8f;
        w.residents[2].pos = {102, 0, 100};
        w.residents[2].personality.generosity = 0;
        w.residents[0].personality.generosity = .95f;
        for (Id actor : {0, 2})
          for (int n = 0; n < 2; ++n) {
            Item item;
            item.id = Id(w.items.size());
            item.kind = ItemKind::Food;
            item.owner = w.residents[actor].account;
            item.carrier = actor;
            item.pos = w.position(actor);
            w.items.push_back(item);
            w.residents[actor].items.push_back(item.id);
            if (actor == 0)
              choiceGift = item.id;
          }
        if (w.talk(1, 2, 5) != "choice.selfish" || w.items[choiceGift].carrier != 0)
          throw std::runtime_error("Selfish local request did not refuse before any handover");
        w.households.push_back({0, 0, {0, 1}, {}});
        w.rebuildHouseholds();
        w.relationships[1] = {0, 1, .6f, w.time - 3600, 0};
        w.residents[0].automatic = true;
        if (!w.householdDecision(0) || w.residents[0].route.empty())
          throw std::runtime_error("Helpful housemate failed to choose a real walking errand");
        choiceMoney = w.internalMoney();
        choicePrior = w.position(0);
        app.setFirstPerson(false);
        app.selected = 0;
        w.residents[0].automatic = true;
        app.currentFloor = 0;
        app.cameraFocus = w.position(0);
        app.observerHeight = 0;
        app.distance = 12;
        app.pitch = .45f;
        app.behaviorOpen = app.drawerOpen = true;
        app.drawerSlide = 1;
        app.tab = 0;
        std::cout << "CHOICES PLAYTEST: selfish refusal, real household decision and walking meal "
                     "errand\n";
      } else if (panel == "information-play") {
        auto &w = *app.world;
        while (!w.events.empty())
          w.events.pop();
        for (auto &r : w.residents) {
          w.clockOut(r.id);
          w.leaveQueue(r.id);
          r.automatic = false;
          r.route.clear();
          ++r.routeVersion;
          r.task = TaskKind::None;
          r.activity = Activity::Idle;
          r.role = Role::Unemployed;
          r.jobSite = r.employer = none;
          r.pos = {150 + r.id * 2.f, 0, 150};
          r.age = 30;
          w.lives[r.id].born = w.time - r.age * 31536000.;
          r.hunger = r.thirst = r.bladder = .1f;
          r.hygiene = r.energy = 1;
          r.needsAt = w.time;
        }
        w.crowd.clear();
        for (auto &f : w.facilities)
          if (f.floor == 0) {
            if (f.kind == FacilityKind::Water && informationService == none) {
              informationService = f.id;
              f.pos = {120, 0, 110};
            } else if (f.kind == FacilityKind::Terminal && informationTerminal == none) {
              informationTerminal = f.id;
              f.pos = {110, 0, 110};
              f.owner = w.dormAccount;
              f.price = 20;
            } else
              continue;
            f.open = f.publicAccess = true;
            f.staffNeeded = 0;
            f.opensAt = 0;
            f.openHours = 24;
          }
        if (informationService == none || informationTerminal == none)
          throw std::runtime_error("Information playtest needs real water and terminal facilities");
        w.invalidateGeometry(0);
        w.residents[0].pos = {120, 0, 114};
        auto &receiver = w.residents[1];
        receiver.pos = {110, 0, 116};
        for (Id id : receiver.items) {
          auto &item = w.items[id];
          if (item.kind == ItemKind::Phone || item.kind == ItemKind::Laptop) {
            item.carrier = none;
            item.pos = receiver.pos;
          }
        }
        std::erase_if(receiver.items, [&](Id id) { return w.items[id].carrier != 1; });
        receiver.terminal = none;
        receiver.terminalUntil = 0;
        informationFact = w.observeInformation(0, InformationKind::Service, informationService);
        w.shareInformation(0, 1, informationFact, true);
        if (w.hasDevice(1) || w.residentInformation.contains(1))
          throw std::runtime_error("Offline recipient learned a pending device report");
        informationBalance = w.accounts[receiver.account].balance;
        informationOwnerBalance = w.accounts[w.operatingAccount(informationTerminal)].balance;
        w.travel(1, w.accessible(w.facilities[informationTerminal].pos + Vec3{0, 0, 1.6f}),
                 TaskKind::None, none);
        app.setFirstPerson(false);
        app.selected = 1;
        w.residents[0].automatic = false;
        app.currentFloor = 0;
        app.cameraFocus = receiver.pos;
        app.observerHeight = 0;
        app.distance = 12;
        app.pitch = .5f;
        app.informationScreen = app.drawerOpen = true;
        app.drawerSlide = 1;
        app.tab = 0;
        informationPrior = w.position(1);
        std::cout << "INFORMATION PLAYTEST: offline pending report, walking to a paid terminal\n";
      } else if (panel == "storage-play") {
        auto &w = *app.world;
        for (auto &r : w.residents) {
          w.clockOut(r.id);
          w.leaveQueue(r.id);
          r.automatic = false;
          r.route.clear();
          ++r.routeVersion;
          r.task = TaskKind::None;
          r.activity = Activity::Idle;
          r.role = Role::Unemployed;
          r.jobSite = r.employer = none;
          r.age = 30;
          w.lives[r.id].born = w.time - r.age * 31536000.;
          r.hunger = r.thirst = r.bladder = .1f;
          r.energy = r.hygiene = 1;
          r.needsAt = w.time;
          r.routine.sleepStart = 22;
          r.routine.sleepHours = 8;
        }
        w.crowd.clear();
        pantryFacility = w.nearestAt({0, 0, 0}, FacilityKind::Locker);
        Id shop = none;
        for (const auto &f : w.facilities)
          if (f.floor == 0 && f.kind == FacilityKind::Shop) {
            shop = f.id;
            break;
          }
        if (shop == none || pantryFacility == none)
          throw std::runtime_error("Storage playtest needs real shop and lockers");
        for (auto [id, role] : {std::pair{Id(2), Role::Courier}, std::pair{Id(3), Role::Vendor}}) {
          w.chooseJob(id, role, shop);
          auto &r = w.residents[id];
          r.automatic = true;
          r.routine.shiftStart = 0;
          r.routine.shiftHours = 24;
          r.routine.daysOff = 0;
          r.pos = w.accessible(w.facilities[shop].pos + Vec3{id == 2 ? 6.f : -6.f, 0, 8});
        }
        w.facilities[shop].opensAt = 0;
        w.facilities[shop].openHours = 24;
        w.residents[0].pos = w.accessible(w.facilities[pantryFacility].pos + Vec3{7, 0, 7});
        w.residents[1].pos = w.accessible(w.facilities[pantryFacility].pos + Vec3{-8, 0, 7});
        w.residents[1].hunger = .8f;
        w.households.push_back({0, 0, {0, 1}, {}});
        w.rebuildHouseholds();
        w.relationships[1] = {0, 1, .8f, w.time - 3600, 0};
        w.residentPlans[0].storageGroup = 0;
        w.travel(0, w.serviceApproach(pantryFacility), TaskKind::StorageRent, pantryFacility);
        pantryOrder = w.order(0, shop, ItemKind::Food);
        app.setFirstPerson(false);
        app.selected = 0;
        app.currentFloor = 0;
        app.cameraFocus = w.facilities[pantryFacility].pos;
        app.observerHeight = 0;
        app.distance = 12;
        app.pitch = .35f;
        app.orbit = .5f;
        app.storageScreen = true;
        app.selectedStorageFacility = pantryFacility;
        app.drawerOpen = true;
        app.drawerSlide = 1;
        app.tab = 0;
        std::cout << "STORAGE PLAYTEST: walking to rent, vendor and courier commute, actual food "
                     "checkout\n";
      }
      if (panel == "daily-life" || panel == "prison-rescue" || panel == "spreading-fire") {
        auto &w = *app.world;
        for (auto &r : w.residents) {
          w.clockOut(r.id);
          w.leaveQueue(r.id);
          r.automatic = false;
          r.route.clear();
          ++r.routeVersion;
          r.task = TaskKind::None;
          r.activity = Activity::Idle;
          r.role = Role::Unemployed;
          r.jobSite = r.employer = none;
          r.age = 30;
          w.lives[r.id].born = w.time - r.age * 31536000.;
          r.hunger = r.thirst = r.bladder = .1f;
          r.energy = r.hygiene = 1;
          r.needsAt = w.time;
        }
        w.crowd.clear();
        auto place = [&](Id id, Vec3 p) { w.residents[id].pos = w.accessible(p); };
        auto item = [&](ItemKind kind, Id carrier, Vec3 p, float condition = 1.f) {
          Item i;
          i.id = Id(w.items.size());
          i.kind = kind;
          i.owner = w.residents[0].account;
          i.carrier = carrier;
          i.pos = p;
          i.durability = condition;
          w.items.push_back(i);
          if (carrier != none)
            w.residents[carrier].items.push_back(i.id);
          return i.id;
        };
        if (playLife) {
          lifeSchool = w.nearestAt({0, 0, 0}, FacilityKind::School);
          auto &school = w.facilities[lifeSchool];
          school.opensAt = 0;
          school.openHours = 24;
          w.chooseJob(2, Role::Teacher, lifeSchool);
          auto &teacher = w.residents[2];
          teacher.automatic = true;
          teacher.routine.shiftStart = 0;
          teacher.routine.shiftHours = 24;
          teacher.routine.daysOff = 0;
          teacher.routine.sleepStart = 22;
          teacher.routine.sleepHours = 8;
          place(2, school.pos + Vec3{-7, 0, -5});
          place(0, school.pos + Vec3{7, 0, 18});
          place(1, school.pos + Vec3{7, 0, 4});
          w.households.push_back({0, 0, {0, 1}, {}});
          w.rebuildHouseholds();
          w.relationships[1] = {0, 1, .8f, w.time - 3600, 0};
          w.relationships[1].conversations = 12;
          w.residents[0].aggression = .1f;
          w.residents[0].automatic = true;
          w.residents[1].hunger = .8f;
          item(ItemKind::Food, 0, w.position(0));
          lifeGift = item(ItemKind::Food, 0, w.position(0));
          auto &p = w.residentPlans[0];
          p.nextShopping = p.nextCareer = p.nextBusiness = p.nextListing = w.time + 86400;
          p.nextHousehold = w.time;
          lifePrior = w.position(0);
          w.schedule(w.time + 1, EventKind::Decide, 0);
          w.schedule(w.time + 1, EventKind::Decide, 2);
          app.householdOpen = app.educationOpen = true;
          app.tab = 0;
          app.scrollOffset = 0;
          app.currentFloor = school.floor;
          app.cameraFocus = (w.position(0) + school.pos) * .5f;
          std::cout << "LIFE PLAYTEST: hungry housemate, stocked donor, teacher walking to class\n";
        } else if (playRescue) {
          rescueJail = w.nearestAt({0, 0, 0}, FacilityKind::Jail);
          Vec3 intake = w.facilities[rescueJail].pos + Vec3{2, 0, 3};
          place(1, intake);
          place(0, intake + Vec3{8, 0, 2});
          auto &prisoner = w.residents[1];
          prisoner.activity = Activity::Jailed;
          prisoner.target = rescueJail;
          prisoner.releaseAt = w.time + 86400;
          CustodyRecord c;
          c.resident = 1;
          c.jail = rescueJail;
          c.bookedAt = c.careAt = w.time;
          c.sentenceUntil = prisoner.releaseAt;
          w.custodyRecords[1] = c;
          item(ItemKind::Tools, 0, w.position(0));
          w.travel(0, w.position(1) + Vec3{1.2f, 0, 0}, TaskKind::None, none);
          app.currentFloor = w.facilities[rescueJail].floor;
          app.cameraFocus = w.position(1);
          app.securityScreen = true;
          app.tab = 0;
          std::cout
              << "RESCUE PLAYTEST: walking to an unattended restrained prisoner with owned tools\n";
        } else {
          Id source = w.nearestAt({0, 0, 0}, FacilityKind::Food);
          spreadTarget = w.nearestAt({0, 0, 0}, FacilityKind::Shop);
          for (auto [id, p] :
               {std::pair{source, Vec3{150, 0, 160}}, std::pair{spreadTarget, Vec3{160, 0, 160}}}) {
            auto &f = w.facilities[id];
            std::erase(w.floorFacilities[f.floor], id);
            f.floor = 0;
            f.pos = p;
            f.manager = none;
            f.stock = 1000;
            w.floorFacilities[0].push_back(id);
          }
          w.invalidateGeometry(0);
          place(0, {155, 0, 180});
          burntItem = item(ItemKind::Phone, none, {151, 0, 160}, .01f);
          w.ignite(source, 1);
          app.currentFloor = 0;
          app.cameraFocus = {155, 0, 160};
          app.emergencyScreen = true;
          app.tab = 0;
          std::cout
              << "FIRE PLAYTEST: growing flames, exposed business and a physical possession\n";
        }
        app.setFirstPerson(false);
        app.selected = 0;
        app.drawerOpen = true;
        app.drawerSlide = 1;
        app.observerHeight = 0;
        app.distance = 15;
        app.pitch = .38f;
        app.orbit = .4f;
      }
      if (panel == "queue-flow") {
        auto &w = *app.world;
        flowWorkplace = w.residents[226].jobSite;
        if (flowWorkplace == none || w.residents[226].role != Role::Vendor)
          throw std::runtime_error("Crowd fixture has no original clerk");
        for (const auto &r : w.residents)
          if (w.legacyServiceDeparture(r.id) != none)
            flowCohort.emplace_back(r.id, w.position(r.id));
        if (flowCohort.size() < 12)
          throw std::runtime_error("Crowd fixture has no shared-exit blockage");
        app.selected = 226;
        app.setFirstPerson(false);
        app.currentFloor = 0;
        app.cameraFocus = w.position(226);
        app.distance = 13;
        app.pitch = .3f;
        app.drawerOpen = true;
        app.drawerSlide = 1;
        app.tab = 0;
        flowPrior = w.position(226);
        std::cout << "FLOW PLAYTEST: loaded unchanged saved crowd with " << flowCohort.size()
                  << " customers sharing an exit; observing the original clerk\n";
      } else if (panel == "body-discovery") {
        auto &w = *app.world;
        auto place = [&](Id id, Vec3 p) {
          auto &r = w.residents[id];
          w.leaveQueue(id);
          w.clockOut(id);
          r.pos = p;
          r.route.clear();
          ++r.routeVersion;
          w.crowd.erase(id);
          r.automatic = false;
          r.activity = Activity::Idle;
          r.task = TaskKind::None;
          r.hunger = r.thirst = .1f;
          r.energy = 1;
        };
        place(1, {150, 0, 150});
        place(2, {151, 0, 150});
        discoveryBody = Id(w.remains.size());
        w.kill(1, 2);
        discoveryCase = Id(w.incidents.size() - 1);
        // The initial scene represents a corpse moved before the investigating
        // resident arrives. From here all observed movement is simulated.
        w.remains[discoveryBody].pos = {150, 3, 150};
        place(0, {140, 3, 150});
        w.chooseJob(0, Role::Warden, w.nearest(0, FacilityKind::Jail));
        w.travel(0, {148.5f, 3, 151}, TaskKind::None, none);
        if (w.incidents[discoveryCase].reported)
          throw std::runtime_error("Discovery fixture unexpectedly had a direct report");
        app.selected = 0;
        app.setFirstPerson(false);
        app.currentFloor = 1;
        app.cameraFocus = w.position(0);
        app.distance = 10;
        app.pitch = .3f;
        app.drawerOpen = true;
        app.drawerSlide = 1;
        app.tab = 0;
        app.securityScreen = true;
        std::cout
            << "DISCOVERY PLAYTEST: walking to a body on a different floor from the unseen crime\n";
      } else if (panel == "crowd-play") {
        auto &w = *app.world;
        for (auto &r : w.residents) {
          w.leaveQueue(r.id);
          w.clockOut(r.id);
          r.automatic = false;
          r.pos = {100 + r.id * 2.f, 57, 100};
          r.route.clear();
          ++r.routeVersion;
          r.activity = Activity::Idle;
          r.task = TaskKind::None;
          r.hunger = r.thirst = .1f;
          r.energy = r.hygiene = 1;
        }
        w.crowd.clear();
        w.residents[0].pos = {80, 0, 140};
        for (Id id = 1; id <= 16; ++id) {
          float angle = id <= 6 ? (id - 1) * 1.04719755f : (id - 7) * .62831853f;
          float radius = id <= 6 ? .64f : 1.7f;
          w.residents[id].pos = {80 + std::cos(angle) * radius, 0, 140 + std::sin(angle) * radius};
          w.travel(id, {80, 0, 140}, TaskKind::None, none);
        }
        w.focus(0);
        w.moveCrowd(.0001);
        app.selected = 0;
        app.setFirstPerson(true);
        app.drawerOpen = false;
        app.phone = false;
        app.playerYaw = .15f;
        app.playerPitch = 0;
        app.speed = 1;
        std::cout << "CROWD PLAYTEST: controlled resident pressed by sixteen actual approaching "
                     "pedestrians\n";
      } else if (panel == "integrity" || panel == "integrity-fire") {
        auto &w = *app.world;
        int floor = std::min(5, w.config.floors - 1);
        if (panel == "integrity-fire") {
          if (floor == 0)
            throw std::runtime_error("Structural fire demo needs more than one floor");
          Id shop = w.nearest(w.player, FacilityKind::Food);
          auto &source = w.facilities.at(shop);
          int oldFloor = source.floor;
          std::erase(w.floorFacilities[oldFloor], shop);
          source.floor = floor;
          source.pos = {76, floor * 3.f, 100};
          source.manager = none;
          w.floorFacilities[floor].push_back(shop);
          w.invalidateGeometry(oldFloor);
          w.invalidateGeometry(floor);
          w.dormOwner = w.player;
          w.config.accidentRate = 0;
          while (!w.events.empty())
            w.events.pop();
          Id fire = w.ignite(shop, 1);
          w.schedule(w.time + 60, EventKind::FacilityTick, 0);
          w.advance(1800);
          if (w.structuralDangerAt(source.pos) <= 0 || !w.layout(floor).supported(source.pos) ||
              !w.facilityStructuralHold(shop))
            throw std::runtime_error("Sustained fire did not warn or interrupt the business");
          std::cout << "INTEGRITY FIRE: warning and business hold before support failure\n";
          w.advance(1080);
          if (!w.fireOpening(floor, source.pos) || w.fires[fire].contained)
            throw std::runtime_error("Uncontained fire did not cause a physical opening");
          app.cameraFocus = source.pos + Vec3{0, 0, 3};
          std::cout << "INTEGRITY FIRE PASS: running fire weakens a slab and opens the failed section\n";
        } else {
          Vec3 gallery{7, floor * 3.f, 12}, failure{7, floor * 3.f, 4};
          if (!w.damageSlab(floor, gallery, .72f) ||
              !w.damageSlab(floor, gallery + Vec3{8, 0, 0}, .27f) ||
              !w.damageSlab(floor, failure, 1.f) || w.structuralDangerAt(gallery) <= 0 ||
              w.clearPosition(failure) || w.supportHeight(failure, failure.y) >= failure.y)
            throw std::runtime_error("Structural integrity scenario did not produce an unsafe gallery and a hole");
          app.cameraFocus = {10, gallery.y, 8};
          std::cout << "INTEGRITY DEMO: unsafe gallery, damaged slab, and failed section\n";
        }
        w.validate();
        Vec3 focus = app.cameraFocus;
        app.setFirstPerson(false);
        app.currentFloor = floor;
        app.cameraFocus = focus;
        app.distance = 23;
        app.pitch = .84f;
        app.orbit = .65f;
        app.drawerOpen = app.structuralOpen = true;
        app.drawerSlide = 1;
        app.tab = 4;
      } else if (panel == "lift-contact") {
        auto &w = *app.world;
        if (w.lifts.empty() || w.facilities[w.lifts.front().facility].stops.size() < 2)
          throw std::runtime_error("Lift contact demo needs at least two served floors");
        while (!w.events.empty())
          w.events.pop();
        for (auto &r : w.residents) {
          w.leaveQueue(r.id);
          w.clockOut(r.id);
          w.stopWalking(r.id);
          r.activity = Activity::Idle;
          r.automatic = false;
          r.pos = {100.f + r.id * 2, 0, 100};
        }
        w.crowd.clear();
        auto &lift = w.lifts.front();
        auto &facility = w.facilities[lift.facility];
        facility.open = facility.publicAccess = true;
        facility.opensAt = 0;
        facility.openHours = 24;
        facility.staffNeeded = 0;
        int floor = facility.stops[1];
        Vec3 landing = w.liftDoor(floor);
        w.residents[1].pos = landing;
        for (int i = 0; i < 10; ++i)
          w.stepControlledBody(1, {-5, 0, 0}, .1f);
        if (!w.liftLandingGate(floor) || w.position(1).x < w.liftHalfWidth() + .6f ||
            w.position(1).y != landing.y)
          throw std::runtime_error("The empty landing did not stop first-person movement");
        w.residents[1].pos = landing + Vec3{3, 0, 1};
        w.residents[w.player].pos = w.liftDoor(facility.stops.front());
        auto balance = w.accounts[w.residents[w.player].account].balance;
        w.requestLift(w.player, lift.id, floor);
        std::optional<World> approaching;
        for (int i = 0; i < 250; ++i) {
          w.liftTick();
          w.advance(.1 * (1440 / w.config.dayMinutes));
          if (!approaching && lift.moving && landing.y - w.liftHeight(lift.id) < 4) {
            if (!w.liftLandingGate(floor) ||
                std::abs(w.position(w.player).y - w.liftHeight(lift.id)) > .001f)
              throw std::runtime_error("The moving cabin lost its rider or opened the landing early");
            approaching.emplace(w);
          }
          if (approaching && w.residents[w.player].lift == none)
            break;
        }
        if (!approaching || w.liftLandingGate(floor) || w.residents[w.player].lift != none ||
            !w.layout(floor).supported(w.position(w.player)) ||
            w.accounts[w.residents[w.player].account].balance != balance - facility.price)
          throw std::runtime_error("The paid ride did not end on the supported landing");
        float shaftWidth = w.layout(floor).shaftWidth();
        app.setWorld(std::move(*approaching));
        app.helpOpen = false;
        app.setFirstPerson(false);
        app.currentFloor = floor;
        app.cameraFocus = {shaftWidth, floor * 3.f - 1.f, 0};
        app.distance = 14;
        app.pitch = .5f;
        app.orbit = 1.3f;
        std::cout << "LIFT CONTACT PASS: closed gate stopped walking; paid ride reached a real landing\n";
      } else if (panel == "integrity-recovery") {
        auto &w = *app.world;
        constexpr int floor = 5;
        if (w.config.floors <= floor || w.residents.size() < 4)
          throw std::runtime_error("Recovery demo needs six floors and four residents");
        while (!w.events.empty())
          w.events.pop();
        w.time = 8 * 3600;
        w.config.accidentRate = 0;
        w.dormOwner = w.player;
        for (auto &r : w.residents) {
          w.leaveQueue(r.id);
          w.clockOut(r.id);
          w.stopWalking(r.id);
          r.automatic = false;
          r.pos = {100.f + r.id * 2, 0, 100};
          r.activity = Activity::Idle;
          r.hunger = r.thirst = r.bladder = .1f;
          r.hygiene = r.energy = 1;
          r.needsAt = w.time;
        }
        w.crowd.clear();
        Vec3 site{75, 15, 99};
        w.damageSlab(floor, site, 1);
        Id job = w.proposeStructureRecovery(w.player, floor, slabSection(9, 12));
        Id workshop = w.structuralWorks[job].workshop;
        auto &shop = w.facilities[workshop];
        shop.open = shop.hiring = true;
        shop.staffNeeded = 0;
        shop.openHours = 24;
        for (Id id : {2, 3}) {
          auto &r = w.residents[id];
          r.age = 30;
          w.lives[id].born = w.time - r.age * 31536000.;
          r.pos = w.accessible(shop.pos + Vec3{1.6f + (id - 2), 0, 0});
          w.chooseJob(id, Role::Builder, shop.id);
          r.automatic = true;
          r.routine.shiftStart = 0;
          r.routine.shiftHours = 24;
          r.routine.daysOff = 0;
          r.routine.sleepHours = 0;
          w.schedule(w.time + 1, EventKind::Decide, id);
        }
        Id team = w.createConstructionTeam(2, shop.id, 2);
        w.recruitConstructionWorker(2, team, 3);
        w.pay(0, w.dormAccount, w.structuralWorks[job].budget, "playtest-recovery-funding");
        w.fundStructuralWork(w.player, job);
        w.assignStructuralTeam(w.player, job, team);
        w.schedule(w.time + 60, EventKind::FacilityTick, 0);
        const auto &contract = w.structuralWorks[job];
        std::optional<World> shored;
        Id rubble = w.structuralDebris(job);
        for (int step = 0; step < 250 && contract.state != StructuralState::Completed; ++step) {
          w.advance(120);
          if (!shored && contract.shored() && !w.layout(floor).supported(site)) {
            shored.emplace(w);
            std::cout << "RECOVERY: crew delivered materials and installed shoring; slab still open\n";
          }
        }
        if (!shored || !w.items[rubble].consumed || !w.layout(floor).supported(site) ||
            contract.state != StructuralState::Completed || w.accounts[contract.escrow].balance != 0)
          throw std::runtime_error("Recovery did not complete with physical debris hauling and paid work: " +
                                   contract.blocked);
        w.validate();
        shored->validate();
        app.setWorld(std::move(*shored));
        app.helpOpen = false;
        app.setFirstPerson(false);
        app.currentFloor = floor;
        app.cameraFocus = site;
        app.distance = 19;
        app.pitch = .71f;
        app.orbit = .65f;
        app.drawerOpen = app.structuralOpen = true;
        app.drawerSlide = 1;
        app.tab = 4;
        app.openStructuralPlan(job);
        std::cout << "RECOVERY PASS: automatic crew hauled rubble and rebuilt the original section\n";
      } else if (panel == "integrity-fall") {
        auto &w = *app.world;
        int floor = std::min(5, w.config.floors - 1);
        Vec3 site{76, floor * 3.f, 100};
        auto &resident = w.residents[w.player];
        w.leaveQueue(resident.id);
        w.clockOut(resident.id);
        w.stopWalking(resident.id);
        w.crowd.erase(resident.id);
        resident.pos = site + Vec3{-2, 0, 0};
        resident.activity = Activity::Sleeping;
        resident.automatic = false;
        resident.health = 100;
        w.vehicles[2].pos = site + Vec3{1, 0, 1};
        Item parcel;
        parcel.id = Id(w.items.size());
        parcel.owner = resident.account;
        parcel.kind = ItemKind::Laptop;
        parcel.pos = site + Vec3{0, 0, -2};
        w.items.push_back(parcel);
        if (!w.damageSlab(floor, site, 1) || !w.looseBodies.contains(resident.id) ||
            !w.vehicles[2].airborne || !w.airborneItems.contains(parcel.id))
          throw std::runtime_error("A collapsed floor left its occupants suspended");
        double scale = 1440 / w.config.dayMinutes;
        w.advance(.52 * scale);
        if (w.position(resident.id).y >= site.y || w.position(resident.id).y <= site.y - 3 ||
            w.vehicles[2].pos.y >= site.y || w.items[parcel.id].pos.y >= site.y)
          throw std::runtime_error("The fall did not advance through intermediate positions");
        auto landed = w;
        landed.advance(scale);
        if (landed.position(resident.id).y != site.y - 3 || landed.vehicles[2].airborne ||
            landed.airborneItems.contains(parcel.id) || landed.items[parcel.id].owner != parcel.owner)
          throw std::runtime_error("The collapse did not land against the intact floor below");
        app.setFirstPerson(false);
        app.currentFloor = floor;
        app.cameraFocus = site;
        app.distance = 12;
        app.pitch = .55f;
        app.orbit = .75f;
        std::cout << "INTEGRITY FALL PASS: resident, parked car and loose laptop fall to lower support\n";
      } else if (panel == "eviction") {
        auto &w = *app.world;
        Id planner = w.player, tenant = 4, guard = 7;
        w.dormOwner = planner;
        Id home = w.residentHomes[tenant];
        w.housing[home].owner = w.dormAccount;
        Vec3 site = w.homePosition(home);
        auto place = [&](Id who, Vec3 at) {
          auto &r = w.residents[who];
          w.leaveQueue(who);
          w.clockOut(who);
          w.stopWalking(who);
          w.crowd.erase(who);
          r.pos = w.accessible(at);
          r.automatic = false;
          r.activity = Activity::Idle;
          r.age = 30;
          w.lives[who].born = w.time - r.age * 31536000.;
        };
        place(tenant, site + Vec3{0, 0, 1.2f});
        place(planner, site + Vec3{1.4f, 0, 1.2f});
        place(guard, site + Vec3{6, 0, 2});
        w.chooseJob(guard, Role::Warden, w.nearestAt(site, FacilityKind::Jail));
        Id work = w.proposeHomeRemoval(planner, home, 100000);
        w.replyHomeRemoval(tenant, work, false);
        w.beginHomeEviction(planner, work);
        Id incident = w.housingWorks[work].evictionIncident;
        w.wardenRespond(guard);
        if (!w.canEnforce(w.incidents[incident]) || w.residents[guard].route.empty() ||
            w.homeEvictionReady(work) || w.housing[home].tenant != tenant)
          throw std::runtime_error("The resisted eviction did not preserve the lease and dispatch an officer");
        w.validate();
        app.selected = guard;
        app.setFirstPerson(false);
        app.currentFloor = w.housing[home].floor;
        app.cameraFocus = site;
        app.distance = 10;
        app.pitch = .3f;
        app.drawerOpen = true;
        app.drawerSlide = 1;
        app.tab = 0;
        app.securityScreen = true;
        std::cout << "EVICTION DEMO: witnessed dispute, active tenant lease, officer on foot\n";
      } else if (panel == "security-play") {
        auto &w = *app.world;
        auto place = [&](Id id, Vec3 at) {
          auto &r = w.residents[id];
          w.leaveQueue(id);
          w.clockOut(id);
          r.pos = w.accessible(at);
          r.route.clear();
          ++r.routeVersion;
          w.crowd.erase(id);
          r.automatic = false;
          r.task = TaskKind::None;
          r.activity = Activity::Idle;
          r.age = 30;
          w.lives[r.id].born = w.time - r.age * 31536000.;
          r.energy = r.hygiene = 1;
          r.hunger = r.thirst = .1f;
        };
        lawJail = w.nearest(2, FacilityKind::Jail);
        place(0, {150, 3, 150});
        place(1, {151.3f, 3, 150});
        place(2, w.facilities[lawJail].pos + Vec3{2, 0, 2});
        w.chooseJob(2, Role::Warden, lawJail);
        w.residents[2].routine.shiftStart = 0;
        w.residents[2].routine.shiftHours = 24;
        w.residents[2].routine.daysOff = 0;
        w.residents[2].strength = 90;
        w.residents[0].strength = 5;
        w.residents[1].strength = 30;
        Item item;
        item.id = Id(w.items.size());
        item.kind = ItemKind::Phone;
        item.owner = w.residents[0].account;
        item.carrier = 0;
        lawItem = item.id;
        w.items.push_back(item);
        w.residents[0].items.push_back(item.id);
        if (!w.stealItem(1, 0, lawItem, true))
          throw std::runtime_error("Security playthrough robbery fixture failed");
        lawCase = Id(w.incidents.size() - 1);
        w.fileCrimeReport(0, lawCase);
        w.wardenRespond(2);
        app.selected = 2;
        app.setFirstPerson(false);
        app.currentFloor = 0;
        app.cameraFocus = w.position(2);
        app.distance = 12;
        app.pitch = .3f;
        app.drawerOpen = true;
        app.drawerSlide = 1;
        app.tab = 0;
        app.securityScreen = true;
        std::cout << "SECURITY PLAYTEST: actual victim reported a robbery; officer walking to the "
                     "last-seen location on another floor\n";
      } else if (panel == "capital-play") {
        auto &w = *app.world;
        auto &r = w.residents[w.player];
        w.pay(0, r.account, 2000000, "playtest-company-capital");
        w.leaveQueue(r.id);
        w.clockOut(r.id);
        r.pos = w.position(r.id);
        r.route.clear();
        ++r.routeVersion;
        r.automatic = false;
        r.activity = Activity::Idle;
        r.task = TaskKind::None;
        r.hunger = r.thirst = r.bladder = .1f;
        r.hygiene = r.energy = 1;
        r.needsAt = w.time;
        capitalOffice = w.nearest(r.id, FacilityKind::Office);
        for (const auto &o : w.shareOffers)
          if (o.company == w.companyForAccount(w.facilities[capitalOffice].owner)) {
            capitalOffer = o.id;
            break;
          }
        if (capitalOffer == none)
          throw std::runtime_error("Company playthrough needs an actual initial financing offer");
        capitalCompany = w.foundCompany(r.id, app.t("company.default_name"), 1000000);
        w.leaseWorkspace(r.id, capitalCompany, capitalOffice);
        w.chooseJob(r.id, Role::Programmer, capitalOffice);
        r.routine.shiftStart = 0;
        r.routine.shiftHours = 24;
        r.routine.daysOff = 0;
        w.assignCompanyWork(r.id, capitalCompany, r.id, Role::Programmer, 0);
        w.travel(r.id, w.facilities[capitalOffice].pos, TaskKind::Work, capitalOffice);
        app.setFirstPerson(false);
        app.drawerOpen = false;
        app.phone = false;
        app.currentFloor = r.home;
        app.cameraFocus = r.pos;
        app.distance = 11;
        app.pitch = .28f;
        std::cout << "COMPANY PLAYTEST: funded a real company and lease; walking from home to the "
                     "workplace\n";
      } else if (panel == "traffic") {
        auto &w = *app.world;
        auto &r = w.residents[w.player];
        w.pay(0, r.account, 5000000, "playtest-starting-capital");
        r.automatic = false;
        w.leaveQueue(r.id);
        w.clockOut(r.id);
        r.pos = w.position(r.id);
        r.route.clear();
        ++r.routeVersion;
        r.activity = Activity::Idle;
        r.task = TaskKind::None;
        r.hunger = r.thirst = r.bladder = .1f;
        r.hygiene = r.energy = 1;
        r.needsAt = w.time;
        auto dealer = w.vehicles[2].dealer;
        w.travel(r.id, w.facilities[dealer].pos + Vec3{1.5f, 0, -2.f}, TaskKind::None, none);
        app.setFirstPerson(false);
        app.drawerOpen = false;
        app.phone = false;
        app.currentFloor = r.home;
        app.cameraFocus = r.pos;
        app.distance = 13;
        app.pitch = .3f;
        app.observerHeight = 0;
        std::cout << "VEHICLE PLAYTEST: walking from actual home to buy a car at the dealership\n";
      } else if (panel == "construction") {
        auto &w = *app.world;
        constructionJob = playSlab
                              ? w.proposeSlabWork(w.player, 1, replaySlab, false)
                              : w.proposePartition(w.player, 0, {70, 0, 160},
                                                   {78, 0, playAngled ? 168.f : 160.f}, true);
        if (playSlab && !capture.empty()) {
          app.structuralOpen = app.drawerOpen = true;
          app.drawerSlide = 1;
          app.tab = 4;
          app.setFirstPerson(false);
          app.currentFloor = 1;
          app.cameraFocus = replaySlabCentre;
          app.distance = 25;
          app.pitch = .55f;
          auto capturePlan = [&](Id plan, const char *suffix) {
            app.openStructuralPlan(plan);
            app.showStructuralSite(w.structuralWorks[plan]);
            app.frame(0, capture.parent_path() / (capture.stem().string() + suffix));
          };
          capturePlan(constructionJob, "-proposal.ppm");
          Id floorRemoval = w.proposeFloorChange(w.player, 1, false);
          capturePlan(floorRemoval, "-clearance.ppm");
          w.cancelStructuralWork(w.player, floorRemoval);
          app.openStructuralPlan(constructionJob);
        }
        auto &job = w.structuralWorks[constructionJob];
        Money startingBudget = job.budget * (playSlab ? 3 : playAngled ? 2 : 1);
        if (w.accounts[job.payer].balance < startingBudget)
          w.pay(0, job.payer, startingBudget - w.accounts[job.payer].balance,
                "playtest-starting-capital");
        for (Id worker : {2, 3}) {
          auto &r = w.residents[worker];
          w.leaveQueue(worker);
          w.clockOut(worker);
          r.pos = w.position(worker);
          r.route.clear();
          ++r.routeVersion;
          r.activity = Activity::Idle;
          r.task = TaskKind::None;
          r.age = std::max(18, r.age);
          w.lives[r.id].born = w.time - r.age * 31536000.;
          w.chooseJob(worker, Role::Builder, job.workshop);
          r.routine.shiftStart = 0;
          r.routine.shiftHours = 24;
          r.routine.daysOff = 0;
          r.automatic = true;
          r.hunger = r.thirst = r.bladder = .1f;
          r.hygiene = r.energy = 1;
          r.needsAt = w.time;
          w.schedule(w.time + 1, EventKind::Decide, worker);
        }
        Id team = w.createConstructionTeam(2, job.workshop, 2);
        w.recruitConstructionWorker(2, team, 3);
        w.fundStructuralWork(w.player, constructionJob);
        w.assignStructuralTeam(w.player, constructionJob, team);
        app.buildX = "70";
        app.buildZ = playSlab ? "47" : "160";
        app.selectedTeam = team;
        app.structuralOpen = true;
        app.drawerOpen = true;
        app.drawerSlide = 1;
        app.tab = 4;
        app.setFirstPerson(false);
        app.selected = 2;
        app.currentFloor = 0;
        app.cameraFocus = w.position(2);
        app.observerHeight = -.5f;
        app.distance = 11;
        app.pitch = .28f;
        app.orbit = .6f;
        std::cout << "CONSTRUCTION PLAYTEST: funded plan; two hired builders start at their "
                     "actual homes\n";
      } else if (panel == "autonomy") {
        auto &w = *app.world;
        w.config.mode = Mode::Cheat;
        Id shop = none, vendor = none;
        for (const auto &f : w.facilities)
          if (f.floor == 0 && f.kind == FacilityKind::Shop) {
            shop = f.id;
            break;
          }
        for (const auto &r : w.residents) {
          if (r.id > 1 && r.age < 70 && r.role == Role::Unemployed && vendor == none)
            vendor = r.id;
          if (r.role == Role::Courier && r.age < 70 && playCourier == none)
            playCourier = r.id;
        }
        if (shop == none || vendor == none || playCourier == none)
          throw std::runtime_error("Autonomy playtest needs a shop, a vendor and a courier");
        w.setFacilityHours(w.facilities[shop].manager, shop, 0, 24, true);
        for (auto [id, role] :
             {std::pair{vendor, Role::Vendor}, std::pair{playCourier, Role::Courier}}) {
          w.leaveQueue(id);
          w.chooseJob(id, role, shop);
          auto &worker = w.residents[id];
          worker.routine.shiftStart = 0;
          worker.routine.shiftHours = 24;
          worker.routine.daysOff = 0;
          worker.pos =
              w.accessible(w.facilities[shop].pos + Vec3{id == vendor ? -1.6f : 2.5f, 0, -1.6f});
          worker.route.clear();
          ++worker.routeVersion;
          worker.activity = Activity::Idle;
          worker.task = TaskKind::None;
          worker.hunger = worker.thirst = worker.bladder = .1f;
          worker.energy = worker.hygiene = 1;
          worker.needsAt = w.time;
          worker.automatic = true;
          if (role == Role::Vendor)
            w.clockIn(id);
        }
        auto &resident = w.residents[w.player];
        w.leaveQueue(w.player);
        w.clockOut(w.player);
        resident.role = Role::Unemployed;
        resident.jobSite = resident.employer = none;
        resident.pos = w.accessible(w.facilities[shop].pos + Vec3{0, 0, 8});
        resident.route.clear();
        ++resident.routeVersion;
        resident.activity = Activity::Idle;
        resident.task = TaskKind::None;
        resident.hunger = .4f;
        resident.thirst = resident.bladder = .1f;
        resident.energy = resident.hygiene = 1;
        resident.needsAt = w.time;
        resident.automatic = false;
        auto &plan = w.residentPlans[w.player];
        plan.nextShopping = w.time;
        plan.nextCareer = plan.nextBusiness = plan.nextListing = w.time + 3 * 86400;
        plan.nextRecreation = w.time + 86400;
        w.crowd.clear();
        w.travel(w.player, w.facilities[shop].pos + Vec3{0, 0, 3}, TaskKind::None, none);
        app.setFirstPerson(false);
        app.currentFloor = 0;
        app.cameraFocus = resident.pos;
        app.observerHeight = -.8f;
        app.distance = 10;
        app.pitch = .18f;
        app.orbit = .6f;
        app.householdOpen = true;
        app.drawerOpen = true;
        app.drawerSlide = 1;
        app.tab = 0;
        if (demoScroll == 0)
          demoScroll = 570;
        std::cout << "PLAYTEST: walking to the shop; household funds="
                  << w.accounts[resident.account].balance << "\n";
      } else if (panel == "washbasin" || panel == "washing") {
        auto &w = *app.world;
        w.config.mode = Mode::Cheat;
        auto &r = w.residents[w.player];
        w.leaveQueue(w.player);
        w.clockOut(w.player);
        r.route.clear();
        ++r.routeVersion;
        r.automatic = false;
        r.activity = Activity::Idle;
        Id fid = w.nearestAt({0, 0, 0}, FacilityKind::Washbasin);
        auto &basin = w.facilities[fid];
        r.pos = w.accessible(basin.pos + Vec3{0, 0, 2.4f});
        w.crowd.clear();
        for (auto kind : {ItemKind::Tableware, ItemKind::RiceCooker}) {
          Item item;
          item.id = Id(w.items.size());
          item.kind = kind;
          item.owner = r.account;
          item.carrier = r.id;
          item.cleanliness = .15f;
          item.pos = r.pos;
          r.items.push_back(item.id);
          w.items.push_back(item);
        }
        w.joinQueue(r.id, fid);
        if (basin.serving.empty())
          throw std::runtime_error("Washbasin demo failed to reserve a station");
        w.advance(std::max(0., basin.serving.front().until - w.time - basin.duration) + 1, 100000);
        app.setFirstPerson(false);
        app.currentFloor = basin.floor;
        app.cameraFocus = w.position(r.id);
        app.observerHeight = -.9f;
        app.distance = 4.5f;
        app.pitch = .15f;
        app.orbit = .7f;
        app.drawerOpen = panel == "washing";
        app.drawerSlide = app.drawerOpen ? 1.f : 0.f;
        app.tab = 0;
        if (panel == "washing" && demoScroll == 0)
          demoScroll = 570;
      } else if (panel == "personal") {
        auto &w = *app.world;
        w.leaveQueue(w.player);
        auto &r = w.residents[w.player];
        for (Id home = 0; home < Id(w.housing.size()); ++home)
          if (w.housing[home].floor == r.home && w.housing[home].active &&
              w.housing[home].tenant == none &&
              w.housing[home].bed >= w.layout(r.home).tierSize()) {
            w.rentHome(r.id, home);
            break;
          }
        r.route.clear();
        r.activity = Activity::Idle;
        r.pos = w.homePosition(w.residentHomes[w.player]);
        w.crowd.erase(w.player);
        Id cooker = none;
        for (auto kind :
             {ItemKind::Fan, ItemKind::Tableware, ItemKind::RiceCooker, ItemKind::Food}) {
          Item item;
          item.id = Id(w.items.size());
          item.kind = kind;
          item.owner = r.account;
          item.carrier = r.id;
          item.pos = r.pos;
          if (kind == ItemKind::RiceCooker)
            cooker = item.id;
          r.items.push_back(item.id);
          w.items.push_back(item);
        }
        w.usePersonalItem(r.id, cooker);
        app.setFirstPerson(false);
        app.currentFloor = r.home;
        app.cameraFocus = r.pos + Vec3{-4, 0, 0};
        app.distance = 10;
        app.pitch = .08f;
        app.drawerOpen = true;
        app.drawerSlide = 1;
      } else if (panel == "falling") {
        auto &w = *app.world;
        w.config.mode = Mode::Cheat;
        Id victim = w.player == 1 ? 2 : 1;
        for (Id id : {w.player, victim}) {
          w.leaveQueue(id);
          w.clockOut(id);
          auto &r = w.residents[id];
          r.route.clear();
          ++r.routeVersion;
          r.activity = Activity::Idle;
          r.task = TaskKind::None;
          r.automatic = false;
          r.energy = 1;
        }
        w.residents[w.player].pos = {0, 9, 22};
        w.residents[victim].pos = {0, 9, 20.5f};
        w.residents[w.player].strength = 100;
        w.residents[victim].strength = 10;
        w.crowd.clear();
        w.shove(w.player, victim);
        w.advance(.2 * (1440 / w.config.dayMinutes), 100000);
        app.setFirstPerson(false);
        app.currentFloor = 3;
        app.cameraFocus = {3, 9, 25};
        app.distance = 8;
        app.orbit = .45f;
        app.pitch = .32f;
        app.drawerOpen = false;
      } else if (panel == "observer") {
        app.setFirstPerson(false);
        auto &w = *app.world;
        Id resident = std::min<Id>(1, Id(w.residents.size()) - 1);
        app.cameraFocus = w.position(resident);
        app.currentFloor = std::clamp(int(app.cameraFocus.y / 3), 0, w.config.floors - 1);
        app.distance = 5;
        app.pitch = -.2f;
      } else if (panel == "security") {
        app.drawerOpen = true;
        app.drawerSlide = 1;
        app.tab = 0;
        app.securityScreen = true;
      } else if (panel == "import") {
        app.openImporter();
      } else if (panel == "saves" || panel == "save-browser") {
        app.openSaves(panel == "saves");
      } else if (panel == "lobby") {
        app.setFirstPerson(true);
        app.playerYaw = -.35f;
        app.playerPitch = -.08f;
      } else if (panel == "ladder") {
        app.setFirstPerson(true);
        app.world->residents[0].pos = app.world->layout().landing(0, 0);
        app.playerYaw = 3.14159f;
      } else if (panel == "tower") {
        app.setFirstPerson(false);
        app.cutaway = false;
        app.currentFloor = 25;
        app.cameraFocus = {};
        app.distance = 750;
        app.pitch = .2f;
      } else if (panel == "atrium") {
        app.setFirstPerson(true);
        app.world->residents[0].pos = {0, 33, 0};
        app.currentFloor = 11;
        app.playerYaw = 1.5707963f;
        app.playerPitch = 1.15f;
      } else if (panel == "characters") {
        app.setFirstPerson(true);
        auto &w = *app.world;
        app.currentFloor = 0;
        app.playerYaw = 0;
        app.playerPitch = -.12f;
        w.residents[0].pos = {0, 0, 6};
        w.residents[0].route.clear();
        for (Id id = 1; id < w.residents.size(); ++id) {
          auto &r = w.residents[id];
          r.route.clear();
          r.activity = Activity::Idle;
          r.pos = {float(int(id % 5) - 2) * 1.15f, 0, 2 - float(id / 5) * 2};
          app.characterHeading[id] = 3.1415927f;
        }
      } else if (panel == "crowd") {
        app.setFirstPerson(true);
        auto &w = *app.world;
        Id kitchen = w.nearestAt({0, 30, 0}, FacilityKind::Food);
        w.residents[0].pos = w.accessible(w.facilities[kitchen].pos + Vec3{0, 0, 9});
        app.currentFloor = w.facilities[kitchen].floor;
        app.playerYaw = 0;
      } else if (panel == "assets") {
        app.setFirstPerson(true);
        app.world->residents[app.selected].pos = {-11, 0, 13};
        app.playerYaw = .45f;
        app.playerPitch = -.18f;
      } else if (panel == "style") {
        app.phone = true;
        app.networkTab = 5;
      } else if (panel == "closet") {
        auto &h = app.world->housing[app.world->residentHomes[0]];
        h.decor.closetOpen = true;
        app.setFirstPerson(true);
        app.world->residents[0].pos = {-2.5f, 0, -6.5f};
        app.playerYaw = -.6f;
        app.playerPitch = -.14f;
      } else if (panel == "firstperson")
        app.setFirstPerson(true);
      else if (panel == "parking") {
        app.phone = true;
        app.networkTab = 4;
        app.networkScroll = 760;
      } else if (panel == "programming" || panel == "editing" || panel == "administration" ||
                 panel == "administration-done") {
        app.phone = true;
        app.networkTab = 3;
        auto &w = *app.world;
        Id f = w.nearest(0, FacilityKind::Office);
        w.chooseJob(0,
                    panel == "programming" ? Role::Programmer
                    : panel == "editing"   ? Role::VideoEditor
                                           : Role::Administrator,
                    f);
        w.residents[0].routine.shiftStart = 0;
        w.residents[0].routine.shiftHours = 24;
        w.residents[0].pos = w.facilities[f].pos + Vec3{0, 0, -1.6f};
        w.residents[0].route.clear();
        if (panel == "administration" || panel == "administration-done") {
          w.facilities[w.nearest(0, FacilityKind::Food)].stock = 20;
          w.facilities[w.nearest(0, FacilityKind::Water)].condition = .35f;
        }
        app.office = w.officeOrder(0);
        if (panel == "administration-done") {
          w.residents[0].automatic = false;
          w.clockIn(0);
          w.officeTick();
          for (int n = 0; n < 11; ++n) {
            w.time += 60;
            w.officeTick();
          }
          std::vector<int> answer;
          for (int slot = 0; slot < 4; ++slot)
            answer.push_back((slot + w.officeOrders[app.office].brief) % 4);
          w.submitOffice(app.office, answer);
        }
      } else if (panel == "medical") {
        app.phone = true;
        app.networkTab = 6;
      } else if (panel == "network")
        app.phone = true;
      else if (panel == "ending") {
        app.world->config.mode = Mode::Survival;
        app.world->kill(app.world->player);
      } else if (panel == "fire" || panel == "emergency" || panel == "response" ||
                 panel == "emergency-error") {
        auto &w = *app.world;
        Id f = w.nearest(w.player, FacilityKind::Food);
        Id fire = w.ignite(f, .65f);
        w.fires[fire].smoke = .65f;
        if (panel == "response") {
          Id station = w.nearest(2, FacilityKind::FireStation);
          w.chooseJob(2, Role::Firefighter, station);
          auto &crew = w.residents[2];
          crew.routine.shiftStart = 0;
          crew.routine.shiftHours = 24;
          crew.routine.daysOff = 0;
          crew.pos = w.accessible(w.facilities[station].pos + Vec3{0, 0, -1.6f});
          crew.route.clear();
          w.requestFireResponse(w.dormOwner, fire);
          w.assignFirefighter(2, fire);
          crew.pos = w.fireApproach(fire);
          crew.route.clear();
          w.beginExtinguish(2, fire);
        }
        w.residents[w.player].pos = w.accessible(
            w.facilities[f].pos + (panel == "response" ? Vec3{8, 0, -8} : Vec3{0, 0, 12}));
        w.residents[w.player].route.clear();
        app.currentFloor = w.facilities[f].floor;
        app.setFirstPerson(true);
        app.playerYaw = panel == "response" ? -2.3561945f : 0;
        if (panel == "emergency-error")
          app.act([&] { w.beginExtinguish(w.player, fire); });
        app.drawerOpen = panel == "emergency" || panel == "emergency-error";
        app.drawerSlide = app.drawerOpen ? 1 : 0;
        app.tab = 0;
        app.emergencyScreen = true;
      } else if (panel == "companies" || panel == "equity" || panel == "equity-offers") {
        app.drawerOpen = true;
        app.drawerSlide = 1;
        app.tab = 2;
        app.companyScreen = true;
        auto &w = *app.world;
        w.pay(0, w.residents[w.player].account, 100000, "demo-company-capital");
        app.selectedCompany = w.foundCompany(w.player, app.t("company.default_name"), 60000);
        Id f = w.nearest(w.player, FacilityKind::Office);
        w.leaseWorkspace(w.player, app.selectedCompany, f);
        if (panel == "equity" || panel == "equity-offers") {
          app.companyEquity = true;
          app.capitalTerms = panel == "equity-offers";
          app.scrollOffset = 470;
          w.listShares(w.player, app.selectedCompany, 1500, 10, true);
        }
      } else if (panel == "work")
        app.tab = 2;
      else if (panel == "facilities")
        app.tab = 1;
      else if (panel == "housing")
        app.tab = 3;
      else if (panel == "manager")
        app.tab = 4;
      else if (panel == "vehicles") {
        app.phone = true;
        app.networkTab = 4;
      }
    }
    if (playChimney) {
      auto &w = *app.world;
      for (auto &r : w.residents) {
        w.clockOut(r.id);
        w.leaveQueue(r.id);
        r.automatic = false;
        r.route.clear();
        ++r.routeVersion;
        r.task = TaskKind::None;
        r.activity = Activity::Idle;
        r.role = Role::Unemployed;
        r.jobSite = r.employer = none;
        r.pos = {100 + r.id * 2.f, 57, 100};
        r.needsAt = w.time;
      }
      w.crowd.clear();
      w.dormOwner = w.player;
      auto move = [&](FacilityKind kind, Vec3 at) {
        Id id = w.nearestAt({0, 0, 0}, kind);
        auto &f = w.facilities[id];
        std::erase(w.floorFacilities[f.floor], id);
        f.pos = at;
        f.floor = int(at.y / 3);
        f.manager = none;
        f.staffNeeded = 0;
        w.floorFacilities[f.floor].push_back(id);
        w.invalidateGeometry(f.floor);
        return id;
      };
      chimneySource = move(FacilityKind::Office, {4, 0, 0});
      chimneyTarget = move(FacilityKind::Shop, {7, 3, 0});
      Id destination = move(FacilityKind::Food, {150, 0, 150});
      w.facilities[destination].owner = w.residents[0].account;
      w.pay(0, w.residents[0].account, 1000000, "chimney-fixture-capital");
      chimneyShipment = w.requestStock(0, destination, 100);
      auto &crate = w.items[w.freight[chimneyShipment].item];
      crate.pos = {7.7f, 3, 3};
      crate.durability = .001f;
      w.residents[0].pos = {8, 3, 5};
      w.residents[0].hunger = w.residents[0].thirst = .1f;
      w.residents[0].energy = 1;
      chimneyPrior = w.position(0);
      w.ignite(chimneySource, 1);
      app.selected = 0;
      app.setFirstPerson(false);
      app.currentFloor = 1;
      app.cameraFocus = {6, 3, 0};
      app.distance = 16;
      app.orbit = .65f;
      app.pitch = .3f;
      app.emergencyScreen = true;
      app.tab = 0;
      app.drawerOpen = true;
      app.drawerSlide = 1;
      std::cout << "CHIMNEY PLAYTEST: lower fire, upper resident and real imported cargo beside an "
                   "open atrium\n";
    }
    if (demo && demoLook) {
      app.setFirstPerson(true);
      app.playerYaw = demoYaw;
      app.playerPitch = demoPitch;
    }
    if (demo && animate) {
      app.paused = false;
      if (playAutonomy || playConstruction || playVehicles || playCompany || playSecurity ||
          playCrowd || playQueueFlow || playDiscovery || playLife || playRescue || playFire ||
          playStorage || playCrew || playEstates || playChimney || playInformation || playChoices ||
          playHistory || playDaily || playCoord || playFamily)
        app.speed = 6;
    }
    if (computeTest) {
      std::vector<std::array<float, 4>> needs(100000);
      for (std::size_t i = 0; i < needs.size(); ++i)
        needs[i] = {float(i % 100) / 100, .4f, .7f, .5f};
      auto result = app.renderer->pressure(needs);
      float error = 0;
      for (std::size_t i = 0; i < needs.size(); ++i) {
        auto n = needs[i];
        float expected =
            std::clamp(n[0] * .3f + n[1] * .35f + (1 - n[2]) * .15f + (1 - n[3]) * .2f, 0.f, 1.f);
        error = std::max(error, std::abs(result[i] - expected));
      }
      std::cout << "Compute parity: " << needs.size() << " residents; maximum error " << error
                << '\n';
      if (error > 1e-5f)
        throw std::runtime_error("GPU/CPU mismatch");
    }
    if (skinTest) {
      float maximum = 0;
      std::size_t checked = 0;
      for (const char *name :
           {"resident_Male", "resident_Female", "resident_Male_lod", "resident_Female_lod"})
        for (int pose = 0; pose < int(CharacterPose::Count); ++pose)
          for (int pattern = 0; pattern < 3; ++pattern) {
            CharacterStyle style;
            style.pattern = pattern;
            style.height = 1.53f;
            style.shirt = {.25f, .6f, .3f, 1};
            style.trousers = {.2f, .15f, .5f, 1};
            style.skin = {.9f, .8f, .7f, 1};
            auto previous = CharacterPose((pose + int(CharacterPose::Count) - 1) %
                                          int(CharacterPose::Count)),
                 current = CharacterPose(pose);
            std::vector<Vertex> reference;
            app.assets.appendCharacter(reference, name, {3, 12, -7}, .39f, previous, current, .63f,
                                       .7f, .75f, style);
            auto request = app.assets.characterSkin(name, 0, {3, 12, -7}, .39f, previous, current,
                                                    .63f, .7f, .75f, style);
            auto gpu = app.renderer->testSkinVertices({request}, request.count);
            if (gpu.size() != reference.size())
              throw std::runtime_error("GPU character count mismatch");
            for (std::size_t n = 0; n < gpu.size(); ++n) {
              std::array<float, 16> actual, expected;
              std::memcpy(actual.data(), &gpu[n], sizeof(Vertex));
              std::memcpy(expected.data(), &reference[n], sizeof(Vertex));
              for (int k = 0; k < 16; ++k) {
                if (!std::isfinite(actual[k]))
                  throw std::runtime_error("Non-finite GPU skin output");
                maximum = std::max(maximum, std::abs(actual[k] - expected[k]));
              }
            }
            checked += gpu.size();
          }
      std::vector<SkinRequest> batch;
      std::vector<Vertex> batchReference;
      for (const char *name : {"resident_Male", "resident_Female_lod", "resident_Male_lod"}) {
        auto first = std::uint32_t(batchReference.size());
        CharacterStyle style;
        style.pattern = int(batch.size());
        Vec3 position{float(batch.size()) * 3, batch.size() == 2 ? 5997.f : 0.f, -2};
        app.assets.appendCharacter(batchReference, name, position, .8f, CharacterPose::Walk,
                                   CharacterPose::Climb, .3f, 1.7f, .8f, style);
        batch.push_back(app.assets.characterSkin(name, first, position, .8f, CharacterPose::Walk,
                                                 CharacterPose::Climb, .3f, 1.7f, .8f, style));
      }
      auto batchOutput = app.renderer->testSkinVertices(batch, batchReference.size());
      for (std::size_t n = 0; n < batchReference.size(); ++n)
        if (length(batchOutput[n].p - batchReference[n].p) >
                (batchReference[n].p.y > 1000 ? .002f : .0001f) ||
            length(batchOutput[n].normal - batchReference[n].normal) > .0001f)
          throw std::runtime_error("Batched GPU skinning palette/output range failure");
      bool rejected = false;
      batch[1].first = 0;
      try {
        app.renderer->testSkinVertices(batch, batchReference.size());
      } catch (const std::runtime_error &) {
        rejected = true;
      }
      if (!rejected)
        throw std::runtime_error("Overlapping GPU skin output was accepted");
      app.renderer->setSkinRequests({});
      std::cout << "GPU skin parity: " << checked << " vertices; maximum component error "
                << maximum << "\n";
      if (maximum > .0001f)
        throw std::runtime_error("GPU skinning parity failure");
    }
    double last = glfwGetTime(), renderStart = last;
    if (demo) {
      app.scrollOffset = demoScroll;
      if (panel == "help")
        app.helpScroll = demoScroll;
    }
    while (!glfwWindowShouldClose(window) && (maxFrames <= 0 || frames < maxFrames)) {
      glfwPollEvents();
      double now = glfwGetTime();
      float dt = fixedStep > 0 ? fixedStep : std::clamp(float(now - last), .001f, .05f);
      last = now;
      std::filesystem::path frameCapture =
          !capture.empty() && maxFrames > 0 && frames == maxFrames - 1 ? capture
                                                                       : std::filesystem::path{};
      if (playFamily) {
        auto &w = *app.world;
        if (frames == 2 && !capture.empty())
          frameCapture = capture.parent_path() / (capture.stem().string() + "-pregnant.ppm");
        if (familyChild == none && w.births > familyBirths) {
          familyChild = Id(w.residents.size() - 1);
          const auto &child = w.residents.at(familyChild);
          const auto &life = w.lives.at(familyChild);
          if (w.residents.size() != 41 || w.births != familyBirths + 1 || child.age != 0 ||
              life.mother != 0 || life.father != 1 || w.guardianOf(familyChild) != 0 ||
              std::abs(life.born - familyDue) > .01 ||
              w.lives.at(0).pregnantUntil >= 0 || w.accounts[child.account].balance != 0 ||
              w.internalMoney() != familyMoney ||
              w.accounts[w.residents[0].account].balance != familyMotherCash ||
              w.accounts[w.residents[1].account].balance != familyFatherCash)
            throw std::runtime_error(
                "Scheduled birth lost identity, parents, time or private funds");
          for (const char *language : {"en", "fr", "zh"})
            if (w.displayName(familyChild, language).empty())
              throw std::runtime_error("Newborn has no localized identity");
          const auto childName = child.name;
          // The two adults are already together with the child at the birth site.
          w.offerGuardianship(0, familyChild, 1);
          if (w.guardianOf(familyChild) == 0)
            w.acceptGuardianship(1, familyChild);
          w.validate();
          auto path = std::filesystem::temp_directory_path() /
                      ("mega-family-rendered-" +
                       std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
                       ".mdsave");
          w.save(path);
          auto loaded = World::load(path);
          std::filesystem::remove(path);
          std::filesystem::remove(path.string() + ".meta.json");
          loaded.advance(3600);
          loaded.validate();
          if (loaded.residents.size() != 41 || loaded.births != familyBirths + 1 ||
               loaded.lives.at(familyChild).mother != 0 ||
               loaded.lives.at(familyChild).father != 1 ||
               loaded.guardianOf(familyChild) != 1 ||
               !loaded.residents[familyChild].route.empty() ||
              loaded.residents[familyChild].name != childName ||
              loaded.internalMoney() != familyMoney || loaded.lives.at(0).pregnantUntil >= 0)
            throw std::runtime_error("Family reload duplicated birth or lost the newborn identity");
          app.setWorld(std::move(loaded));
          app.selected = familyChild;
          app.helpOpen = false;
          app.drawerOpen = app.householdOpen = true;
          app.drawerSlide = 1;
          app.tab = 0;
          app.scrollOffset = 825;
          app.cameraFocus = app.world->position(familyChild);
          app.currentFloor = app.world->facilities[familyKitchen].floor;
          app.distance = 20;
          app.pitch = .45f;
          auto &resumed = *app.world;
          resumed.residents[familyChild].hunger = .82f;
          resumed.setDependentFunding(1, familyChild, true);
          resumed.startDependentVisit(1, familyChild);
          app.paused = false;
          if (resumed.lives.at(familyChild).careDestination != familyKitchen)
            throw std::runtime_error("Family replay did not arrange the staffed kitchen visit");
          if (!capture.empty())
            frameCapture = capture.parent_path() / (capture.stem().string() + "-newborn.ppm");
        } else if (familyChild != none && familyFinished < 0) {
          app.cameraFocus = w.position(familyChild);
          if (!familyCareFinished && w.residents[familyChild].hunger < .4f &&
              w.lives.at(familyChild).careEscort == none) {
            const auto &kitchen = w.facilities[familyKitchen];
            if (w.accounts[w.residents[0].account].balance != familyMotherCash ||
                w.accounts[w.residents[1].account].balance != familyFatherCash - kitchen.price ||
                kitchen.stock != familyKitchenStock - 1 || w.internalMoney() != familyMoney)
              throw std::runtime_error("Family replay meal did not settle exactly once");
            familyCareFinished = true;
            w.kill(1);
            if (w.guardianOf(familyChild) != none || w.lives.at(familyChild).formerGuardian != 1)
              throw std::runtime_error("Family replay kept a dead guardian");
            if (!capture.empty())
              frameCapture = capture.parent_path() / (capture.stem().string() + "-vacant.ppm");
            Vec3 meeting = w.accessible(w.position(familyChild) + Vec3{1.1f, 0, 0});
            w.travel(0, meeting, TaskKind::None, none);
          } else if (familyCareFinished && w.residents[0].route.empty() &&
                     w.near(0, w.position(familyChild), 2.5f)) {
            w.assumeGuardianship(0, familyChild);
            familyFinished = frames;
            app.paused = true;
            w.validate();
          }
        }
        if (familyFinished >= 0 && frames >= familyFinished + 10) {
          if (!capture.empty())
            app.frame(dt, capture);
          break;
        }
      }
      if (playCoord) {
        auto &w = *app.world;
        coordMaxStep = std::max({coordMaxStep, length(w.position(0) - coordPrior),
                                 length(w.position(2) - coordCourierPrior)});
        coordPrior = w.position(0);
        coordCourierPrior = w.position(2);
        app.cameraFocus = w.position(0);
        const auto &request = w.householdSupplies[coordRequest];
        if (coordFinished < 0 && request.state == SupplyState::Complete) {
          if (request.order == none || w.orders[request.order].state != OrderState::Delivered ||
              w.items[request.item].owner != w.residents[1].account ||
              w.items[request.item].carrier != 1)
            throw std::runtime_error(
                "Household care bypassed purchase, delivery or owned handover");
          w.consumeItem(1, request.item);
          w.validate();
          auto path = std::filesystem::temp_directory_path() / "mega-coord-rendered.mdsave";
          w.save(path);
          auto loaded = World::load(path);
          std::filesystem::remove(path);
          if (!loaded.items[request.item].consumed ||
              loaded.householdSupplies[coordRequest].state != SupplyState::Complete)
            throw std::runtime_error("Household care lost state on reload");
          coordFinished = frames;
          app.paused = true;
          std::cout << "COORD PLAYTEST: vendor sold actual medicine; courier delivered; helper "
                       "walked and handed over; patient consumed; reload valid\n";
        }
        if (coordFinished >= 0 && frames >= coordFinished + 10) {
          if (!capture.empty())
            app.frame(dt, capture);
          break;
        }
      }
      if (playDaily) {
        auto &w = *app.world;
        dailyMaxStep = std::max(dailyMaxStep, length(w.position(0) - dailyPrior));
        dailyPrior = w.position(0);
        app.cameraFocus = w.position(0);
        if (dailyFinished < 0 && w.items[dailyMeal].consumed &&
            w.residents[0].outfit == dailySpare &&
            w.accounts[w.residents[0].account].balance == dailyCash - 30 &&
            w.residents[0].thirst < .4f) {
          w.validate();
          auto path = std::filesystem::temp_directory_path() / "mega-daily-rendered.mdsave";
          w.save(path);
          auto loaded = World::load(path);
          std::filesystem::remove(path);
          if (!loaded.items[dailyMeal].consumed || loaded.residents[0].outfit != dailySpare ||
              loaded.residentPlans.at(0).lastChange != PlanChange::NoStock ||
              loaded.residentPlans.at(0).changedFacility != dailyClosedWater)
            throw std::runtime_error("Daily actions did not survive reload");
          dailyFinished = frames;
          app.paused = true;
          std::cout << "DAILY PLAN PLAYTEST: no-stock redirect, physical service, conserved money "
                       "and saved reason\n";
        }
        if (dailyFinished >= 0 && frames >= dailyFinished + 10) {
          if (!capture.empty())
            app.frame(dt, capture);
          break;
        }
      }
      if (playHistory) {
        auto &w = *app.world;
        historyMaxStep = std::max(historyMaxStep, length(w.position(4) - historyPrior));
        historyPrior = w.position(4);
        if (historyStage == 0 && w.residents[4].route.empty()) {
          w.useTerminal(4, historyTerminal, 5);
          w.readMessages(4);
          historyReceived = w.time;
          historyReadFrame = frames;
          historyStage = 1;
          const auto &notes = w.residentInformation.at(4);
          if (std::any_of(notes.begin(), notes.end(),
                          [&](const Information &i) { return i.id == historyFact; }))
            throw std::runtime_error("Archive fixture failed to naturally evict its oldest report");
        }
        if (historyStage == 1 && frames >= historyReadFrame + 6) {
          app.selected = 4;
          app.contactMessages(1);
          if (!capture.empty())
            app.frame(0, capture.parent_path() / (capture.stem().string() + "-received.ppm"));
          if (!w.recallMessage(4, historyReportMessage))
            throw std::runtime_error("Delivered report could not be recalled");
          const auto &fact = w.knownInformation(4, historyFact);
          if (fact.origin != 0 || fact.via != 1 || fact.observedAt != historyObserved ||
              fact.learnedAt != historyReceived)
            throw std::runtime_error("Recall refreshed or lost original source/receipt history");
          w.kill(1, none);
          w.validate();
          auto path = std::filesystem::temp_directory_path() /
                      ("mega-history-replay-" +
                       std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
                       ".mdsave");
          w.save(path);
          auto loaded = World::load(path);
          std::filesystem::remove(path);
          const auto &restored = loaded.knownInformation(4, historyFact);
          auto contacts = loaded.knownContacts(0);
          auto unseen = loaded.knownContacts(3);
          if (loaded.residents[1].alive || restored.origin != 0 || restored.via != 1 ||
              restored.learnedAt != historyReceived ||
              loaded.relationshipHistory(0, 1).size() != 16 ||
              std::find(contacts.begin(), contacts.end(), Id(1)) == contacts.end() ||
              std::find(unseen.begin(), unseen.end(), Id(2)) != unseen.end() ||
              loaded.messageHistory(0, 1).size() != 12)
            throw std::runtime_error(
                "Death/reload lost history identity or revealed a hidden actor");
          app.setWorld(std::move(loaded));
          app.helpOpen = false;
          app.selected = 0;
          app.phone = false;
          app.currentFloor = 0;
          app.cameraFocus = app.world->position(4);
          app.distance = 14;
          app.observerHeight = 0;
          app.pitch = .5f;
          app.openHistory(1);
          app.drawerOpen = true;
          app.drawerSlide = 1;
          app.tab = 0;
          historyStage = 2;
          historyFinish = frames;
          app.paused = true;
          auto historyCapture = [&](const std::string &suffix) {
            return capture.empty()
                       ? std::filesystem::path{}
                       : capture.parent_path() / (capture.stem().string() + suffix + ".ppm");
          };
          app.encounterPage = 3;
          app.frame(0, historyCapture("-earliest"));
          if (app.encounterPage != 3)
            throw std::runtime_error("Older encounter page was inaccessible");
          app.encounterPage = 0;
          app.historyTab = 1;
          app.decisionPage = 1;
          app.frame(0, historyCapture("-decisions"));
          if (app.decisionPage != 1)
            throw std::runtime_error("Older decisions were inaccessible");
          app.historyTab = 0;
          app.contactMessages(1);
          app.messagePage = 1;
          app.frame(0, historyCapture("-archive"));
          if (app.messageRows.size() != 12 || app.messagePage != 1 || app.messageCacheActor != 0)
            throw std::runtime_error(
                "Conversation archive lost older messages or crossed actor views");
          app.phone = false;
          app.historyContact = none;
          app.frame(0, historyCapture("-contacts"));
          app.selected = 3;
          app.historyContact = 1;
          app.frame(0, historyCapture("-private"));
          if (app.historyViewer != 3 || app.historyContact != none || !app.historyContacts.empty())
            throw std::runtime_error(
                "Changing the inspected actor leaked another resident's contacts");
          app.selected = 0;
          app.openHistory(1);
          std::cout << "HISTORY PLAYTEST: delivered, recalled with original dates, death/reload "
                       "and older history pages verified\n";
        }
        if (historyFinish >= 0 && frames >= historyFinish + 15) {
          if (!capture.empty())
            app.frame(dt, capture);
          break;
        }
      }
      if (playChoices) {
        auto &w = *app.world;
        choiceMaxStep = std::max(choiceMaxStep, length(w.position(0) - choicePrior));
        choicePrior = w.position(0);
        app.cameraFocus = w.position(0);
        app.scrollOffset = app.behaviorAnchor;
        if (choiceFinish < 0 && w.items[choiceGift].carrier == 1) {
          choiceFinish = frames;
          w.residents[0].automatic = false;
          app.paused = true;
          w.validate();
          if (!capture.empty()) {
            w.save(capture.string() + ".mdsave");
            auto loaded = World::load(capture.string() + ".mdsave");
            if (loaded.items[choiceGift].carrier != 1 || loaded.socialChoices[0].empty() ||
                loaded.socialChoices[2].empty() || loaded.socialChoices[2].back().willing)
              throw std::runtime_error("Choice and real handover did not persist");
            app.selected = 2;
            app.frame(0, capture.parent_path() / (capture.stem().string() + "-refusal.ppm"));
            app.selected = 0;
          }
        }
        if (choiceFinish >= 0 && frames >= choiceFinish + 15) {
          if (!capture.empty())
            app.frame(dt, capture);
          break;
        }
      }
      if (playInformation) {
        auto &w = *app.world;
        informationMaxStep = std::max(informationMaxStep, length(w.position(1) - informationPrior));
        informationPrior = w.position(1);
        if (informationStage == 0 && w.residents[1].route.empty()) {
          w.useTerminal(1, informationTerminal, 5);
          w.readMessages(1);
          const auto &fact = w.knownInformation(1, informationFact);
          if (fact.origin != 0 || fact.channel != InformationChannel::Device ||
              fact.observedAt >= w.time || !w.messages.back().read)
            throw std::runtime_error("Paid computer did not deliver original dated report");
          app.networkTab = 1;
          app.openNetwork();
          app.frame(0, capture.empty()
                           ? std::filesystem::path{}
                           : capture.parent_path() / (capture.stem().string() + "-inbox.ppm"));
          app.phone = false;
          w.followInformation(1, informationFact);
          informationStage = 1;
          std::cout
              << "INFORMATION PLAYTEST: paid owner, received report, following reported address\n";
        } else if (informationStage == 1 && w.residents[1].route.empty()) {
          if (w.hasDevice(1) || !w.near(1, w.facilities[informationService].pos, 3))
            throw std::runtime_error("Reported destination or terminal departure failed");
          informationStage = 2;
          informationFinish = frames;
          app.paused = true;
        }
        app.cameraFocus = w.position(1);
        if (informationFinish >= 0 && frames >= informationFinish + 15) {
          if (!capture.empty())
            app.frame(dt, capture);
          break;
        }
      }
      if (playEstates) {
        auto &w = *app.world;
        estateMaxStep = std::max(estateMaxStep, length(w.position(2) - estatePrior));
        estatePrior = w.position(2);
        if (estateStage == 0 && frames >= 30) {
          w.acceptEstate(2, testEstate);
          app.nextEstateList = 0;
          estateStage = 1;
          if (!capture.empty())
            frameCapture = capture.parent_path() / (capture.stem().string() + "-accepted.ppm");
          std::cout << "ESTATE PLAYTEST: accepted obligations and occupied property; original "
                       "tenant remains\n";
        } else if (estateStage == 1 && frames >= 60) {
          w.residents[2].automatic = true;
          w.estateDecision(2);
          estateStage = 2;
        }
        if (estateStage == 2 && w.items[testInheritance].carrier == 2) {
          estateStage = 3;
          estateFinish = frames;
        }
        if (estateFinish >= 0 && frames >= estateFinish + 30) {
          if (!capture.empty())
            app.frame(dt, capture);
          break;
        }
      }
      if (playCrew) {
        auto &w = *app.world;
        crewMaxStep = std::max(crewMaxStep, length(w.position(3) - crewPrior));
        crewPrior = w.position(3);
        if (!crewCaptured && !w.crewContracts[crewContract].attendance.empty()) {
          crewCaptured = true;
          if (!capture.empty())
            frameCapture = capture.parent_path() / (capture.stem().string() + "-working.ppm");
          std::cout << "CREW PLAYTEST: manual helper reached the assigned work position\n";
        }
        if (crewFinish < 0 && w.projects[crewJob].state == ProjectState::Completed)
          crewFinish = frames;
        app.cameraFocus = w.position(3);
        app.currentFloor = int(app.cameraFocus.y / 3);
        if (crewFinish >= 0 && frames >= crewFinish + 30) {
          if (!capture.empty()) {
            app.frame(dt, capture);
            auto &facility = w.facilities[w.projects[crewJob].facility];
            float oldCondition = facility.condition;
            facility.condition = .62f;
            app.repairDraft = Application::RepairDraft{w.player, facility.id,
                                                       w.surveyRepair(w.player, facility.id)};
            app.drawerOpen = true;
            app.drawerSlide = 1;
            app.tab = 4;
            app.scrollOffset = 0;
            app.frame(0, capture.parent_path() / (capture.stem().string() + "-repair-quote.ppm"));
            facility.condition = oldCondition;
          }
          break;
        }
      }
      if (playStorage) {
        auto &w = *app.world;
        if (pantryLease == none)
          for (const auto &l : w.storageLeases)
            if (l.holder == w.residents[0].account && !l.released)
              pantryLease = l.id;
        if (pantryLease != none && pantryStage == 0 &&
            w.orders[pantryOrder].state == OrderState::Delivered) {
          w.travel(0, w.storagePosition(pantryLease), TaskKind::None, none);
          pantryStage = 1;
          app.selectedStorage = pantryLease;
        }
        if (pantryStage == 1 && w.near(0, w.storagePosition(pantryLease), .08f)) {
          w.setStorageOpen(0, pantryLease, true);
          w.depositStorage(0, pantryLease, w.orders[pantryOrder].item, true);
          w.residents[1].automatic = true;
          w.decide(1, false);
          pantryStage = 2;
          if (!capture.empty())
            frameCapture = capture.parent_path() / (capture.stem().string() + "-pantry.ppm");
          std::cout
              << "STORAGE PLAYTEST: real parcel deposited; hungry housemate walks to pantry\n";
        }
        if (pantryStage == 2 &&
            w.items[w.orders[pantryOrder].item].owner == w.residents[1].account &&
            (w.items[w.orders[pantryOrder].item].carrier == 1 ||
             w.items[w.orders[pantryOrder].item].consumed)) {
          pantryStage = 3;
          pantryFinish = frames;
        }
        if (pantryFinish >= 0 && frames >= pantryFinish + 30) {
          if (!capture.empty())
            app.frame(dt, capture);
          break;
        }
      }
      if (playLife) {
        auto &w = *app.world;
        lifeMaxStep = std::max(lifeMaxStep, length(w.position(0) - lifePrior));
        lifePrior = w.position(0);
        if (lifeStage == 0 && w.items[lifeGift].carrier == 1 && w.operational(lifeSchool)) {
          w.residents[0].automatic = false;
          w.enrollLesson(0, lifeSchool, 0);
          lifeStage = 1;
          app.cameraFocus = w.facilities[lifeSchool].pos;
          app.distance = 8;
          std::cout << "LIFE PLAYTEST: physical meal handover; teacher on site, walking to class\n";
        }
        if (lifeStage == 1 && w.residents[0].activity == Activity::Using &&
            w.residents[0].queuedAt == lifeSchool &&
            w.near(0, w.servicePosition(lifeSchool, 0), .08f) && w.operational(lifeSchool)) {
          for (int q = 0; q < 3; ++q)
            w.answerLesson(0, q, (w.education[0].seed + q) % 4);
          if (!lifeCapture) {
            lifeCapture = true;
            app.scrollOffset = 0;
            if (!capture.empty())
              frameCapture = capture.parent_path() / (capture.stem().string() + "-classroom.ppm");
          }
        }
        if (lifeStage == 1 && w.education.contains(0) && w.education[0].lessons[0] > 0) {
          lifeStage = 2;
          lifeFinish = frames;
          std::cout << "LIFE PLAYTEST: attended lesson and exercises completed; skill "
                    << w.jobSkill(0, Role::Programmer) << "\n";
        }
        if (lifeFinish >= 0 && frames >= lifeFinish + 30) {
          if (!capture.empty())
            app.frame(dt, capture);
          break;
        }
      }
      if (playRescue) {
        auto &w = *app.world;
        if (rescueStage == 0 && w.near(0, w.position(1), 2)) {
          w.startPrisonRescue(0, 1);
          rescueStage = 1;
        }
        if (rescueStage == 1 && w.prisonRescues.contains(0) && !rescueCapture &&
            w.prisonRescues[0].progress >= 60) {
          rescueCapture = true;
          if (!capture.empty())
            frameCapture = capture.parent_path() / (capture.stem().string() + "-working.ppm");
        }
        if (rescueStage == 1 && w.custodyRecords[1].escaped) {
          rescueStage = 2;
          rescueFinish = frames;
        }
        if (rescueFinish >= 0 && frames >= rescueFinish + 30) {
          if (!capture.empty())
            app.frame(dt, capture);
          break;
        }
      }
      if (playChimney) {
        auto &w = *app.world;
        chimneyMaxStep = std::max(chimneyMaxStep, length(w.position(0) - chimneyPrior));
        chimneyPrior = w.position(0);
        if (!chimneyEvacuated && w.smokeAt(w.position(0)) > .02f) {
          if (!w.evacuate(0))
            throw std::runtime_error("Upper resident has no smoke evacuation path");
          chimneyEvacuated = true;
        }
        if (chimneyFinish < 0 && chimneyEvacuated && w.activeFires.contains(chimneyTarget) &&
            w.freight[chimneyShipment].state == FreightState::Lost && w.smokeAt({7, 3, 0}) > .02f &&
            w.dangerAt(w.position(0)) < .025f && length(w.position(0) - Vec3{8, 3, 5}) > 5)
          chimneyFinish = frames;
        if (chimneyFinish >= 0 && frames >= chimneyFinish + 20) {
          if (!capture.empty())
            app.frame(dt, capture);
          break;
        }
      }
      if (playFire) {
        auto &w = *app.world;
        if (fireFinish < 0 && w.activeFires.contains(spreadTarget) &&
            w.items[burntItem].durability == 0)
          fireFinish = frames;
        if (fireFinish >= 0 && frames >= fireFinish + 30) {
          if (!capture.empty())
            app.frame(dt, capture);
          break;
        }
      }
      if (playQueueFlow) {
        auto &w = *app.world;
        auto actual = w.position(226);
        if (frames > 0)
          flowLargestStep = std::max(flowLargestStep, length(actual - flowPrior));
        flowPrior = actual;
        flowCleared = 0;
        for (auto [id, start] : flowCohort)
          if (w.residents[id].alive && w.residents[id].present &&
              length(w.position(id) - start) > 2)
            ++flowCleared;
        auto &r = w.residents[226];
        if (flowFinish < 0 && r.activity == Activity::Working && r.jobSite == flowWorkplace &&
            w.near(226, w.facilities[flowWorkplace].pos, 3) && flowCleared >= 12) {
          flowFinish = frames;
          std::cout << "FLOW PLAYTEST: original clerk physically clocked in; " << flowCleared
                    << " original customers cleared the exit\n";
        }
        app.cameraFocus = actual;
        app.currentFloor = std::clamp(int(actual.y / 3), 0, w.config.floors - 1);
        if (flowFinish >= 0 && frames >= flowFinish + 30) {
          if (!capture.empty())
            app.frame(dt, capture);
          break;
        }
      }
      if (playDiscovery) {
        auto &w = *app.world;
        if (discoveryFinish < 0 && w.bodyVisible(0, discoveryBody)) {
          w.discoverBody(0, discoveryBody);
          discoveryFinish = frames;
          std::cout << "DISCOVERY PLAYTEST: reached the real corpse; reported its actual location "
                       "with no identified killer\n";
        }
        app.cameraFocus = w.position(0);
        if (discoveryFinish >= 0 && frames >= discoveryFinish + 30) {
          if (!capture.empty())
            app.frame(dt, capture);
          break;
        }
      }
      if (playCrowd) {
        auto &w = *app.world;
        w.stepBody(0, {0, 0, -w.walkingSpeed(0, true)}, dt);
        crowdBodyDrift = std::max(crowdBodyDrift, length(w.position(0) - Vec3{80, 0, 140}));
        if (frames > 30)
          crowdCameraStep = std::max(crowdCameraStep, length(app.cameraEye - crowdCameraPrevious));
        crowdCameraPrevious = app.cameraEye;
        for (Id id = 1; id <= 16; ++id)
          if (length(w.position(id) - w.position(0)) < .579f)
            throw std::runtime_error("Crowd camera test disabled body contact");
      }
      if (playSecurity) {
        auto &w = *app.world;
        if (lawStage == 0 && w.residents[1].activity == Activity::Escorted) {
          lawStage = 1;
          if (w.items[lawItem].carrier != 2)
            throw std::runtime_error("Officer did not physically seize the stolen item");
          std::cout << "SECURITY PLAYTEST: officer reached and apprehended the identified robber; "
                       "physically carrying recovered property\n";
        }
        if (lawStage == 1 && !lawEscortCaptured && w.position(2).y > .3f &&
            w.position(2).y < 2.7f) {
          lawEscortCaptured = true;
          if (!capture.empty())
            frameCapture = capture.parent_path() / (capture.stem().string() + "-escort.ppm");
        }
        if (lawStage == 1 && w.residents[1].activity == Activity::Jailed) {
          for (const auto &e : w.evidenceReceipts)
            if (e.item == lawItem)
              lawReceipt = e.id;
          if (lawReceipt == none || w.evidenceReceipts[lawReceipt].locker != lawJail)
            throw std::runtime_error("Seized property never reached the actual jail locker");
          if (verifyCustodyControl) {
            auto prior = w.position(1);
            bool automatic = w.residents[1].automatic;
            bool firstPerson = app.firstPerson;
            float speed = app.speed;
            Id selected = app.selected;
            app.selected = 1;
            app.setFirstPerson(true);
            app.drawerOpen = false;
            if (app.interactionTarget().kind != Application::InteractionKind::Custody)
              throw std::runtime_error("Booked cell did not expose custody controls");
            app.activateInteraction(); // The same dispatch as the E key.
            if (!app.securityScreen || !app.drawerOpen || w.residents[1].queuedAt != none ||
                !w.custodyRecords.at(1).active)
              throw std::runtime_error("Cell interaction altered custody or queued a prisoner");
            app.frame(dt, {});
            app.drawerOpen = false;
            app.frame(dt, {});
            if (w.stepControlledBody(1, {3.6f, 0, 0}, dt) ||
                w.residents[1].activity != Activity::Jailed ||
                length(w.position(1) - prior) > .001f)
              throw std::runtime_error("Cell interaction enabled free prisoner movement");
            app.setFirstPerson(false);
            w.residents[1].automatic = automatic;
            app.selected = selected;
            app.setFirstPerson(firstPerson);
            app.speed = speed;
            app.drawerOpen = true;
            custodyInteractionVerified = true;
            std::cout << "CELL INTERACTION PASS: real escort booked inmate; E opened custody "
                         "controls; closing them preserved detention and safe movement state\n";
          }
          lawStage = 2;
          w.travel(0, w.facilities[lawJail].pos + Vec3{1.6f, 0, 1.6f}, TaskKind::None, none);
          app.selected = 0;
          std::cout << "SECURITY PLAYTEST: real escort reached intake; evidence deposited; victim "
                       "walking to claim it\n";
        }
        if (lawStage == 2 && w.near(0, w.facilities[lawJail].pos, 3) &&
            !w.residents[0].surrendered) {
          w.claimEvidence(0, lawReceipt);
          lawStage = 3;
          lawFinish = frames;
          std::cout << "SECURITY PLAYTEST: owner reached the property desk and collected the "
                       "original stolen phone\n";
        }
        app.cameraFocus = w.position(app.selected);
        app.currentFloor = std::clamp(int(app.cameraFocus.y / 3), 0, w.config.floors - 1);
        if (lawStage == 3 && frames >= lawFinish + 30) {
          if (!capture.empty())
            app.frame(dt, capture);
          break;
        }
      }
      if (playCompany) {
        auto &w = *app.world;
        auto &r = w.residents[w.player];
        if (capitalStage == 0 && r.route.empty() && r.activity == Activity::Working &&
            w.operational(capitalOffice) && w.near(r.id, w.facilities[capitalOffice].pos, 3)) {
          w.useTerminal(r.id, capitalOffice, 120);
          capitalOrder = w.officeOrder(r.id);
          app.office = capitalOrder;
          app.phone = true;
          app.networkTab = 3;
          capitalStage = 1;
          if (!capture.empty())
            frameCapture = capture.parent_path() / (capture.stem().string() + "-working.ppm");
          std::cout << "COMPANY PLAYTEST: reached the actual office; starting an attended "
                       "programming contract\n";
        }
        if (capitalStage == 1) {
          auto &o = w.officeOrders[capitalOrder];
          if (o.total - o.remaining >= 600) {
            w.submitOffice(capitalOrder, {0, 2, 3});
            w.buyShares(r.id, capitalOffer, 100);
            w.companyDividend(r.id, capitalCompany, 10000);
            capitalStage = 2;
            app.phone = false;
            app.drawerOpen = true;
            app.drawerSlide = 1;
            app.companyScreen = true;
            app.companyEquity = true;
            app.tab = 2;
            app.selectedCompany = w.shareOffers[capitalOffer].company;
            app.scrollOffset = 470;
            if (!capture.empty())
              frameCapture = capture.parent_path() / (capture.stem().string() + "-shares.ppm");
            std::cout << "COMPANY PLAYTEST: paid client work submitted; real shares purchased and "
                         "dividend paid\n";
          }
        } else if (capitalStage == 2) {
          Id space = w.expandCompany(r.id, capitalCompany);
          if (!w.facilities[space].open) {
            bool funded = false;
            for (const auto &project : w.projects)
              if (project.facility == space && project.newConstruction &&
                  project.state == ProjectState::Funded)
                funded = true;
            if (!funded)
              throw std::runtime_error("Company expansion has neither an operating lease nor a "
                                       "funded real building contract");
          }
          app.selectedCompany = capitalCompany;
          app.scrollOffset = 950;
          capitalStage = 3;
          capitalFinish = frames;
          std::cout << (w.facilities[space].open
                            ? "COMPANY PLAYTEST: paid for a second operating lease\n"
                            : "COMPANY PLAYTEST: funded a real construction contract; new office "
                              "remains closed pending materials and workers\n");
        }
        app.cameraFocus = w.position(r.id);
        app.currentFloor = std::clamp(int(app.cameraFocus.y / 3), 0, w.config.floors - 1);
        if (capitalStage == 3 && frames >= capitalFinish + 30) {
          if (!capture.empty())
            app.frame(dt, capture);
          break;
        }
      }
      if (playVehicles) {
        auto &w = *app.world;
        auto &r = w.residents[w.player];
        auto &car = w.vehicles[2];
        if (frames > 0 && frames % 600 == 0)
          std::cout << "VEHICLE PLAYTEST: stage " << vehicleStage << " time " << w.time << " car "
                    << car.pos.x << "," << car.pos.y << "," << car.pos.z << " route "
                    << w.vehicleJourneys.contains(car.id) << "\n";
        if (vehicleStage == 0 && r.route.empty() &&
            w.near(r.id, w.facilities[car.dealer].pos, 3.f) && w.operational(car.dealer)) {
          w.buyVehicle(r.id, car.id);
          w.travel(r.id, car.pos + Vec3{1.5f, 0, 0}, TaskKind::None, none);
          vehicleStage = 1;
          std::cout << "VEHICLE PLAYTEST: purchased at the counter; walking to the actual car\n";
        } else if (vehicleStage == 1 && r.route.empty() && w.near(r.id, car.pos, 2.5f)) {
          w.enterVehicle(r.id, car.id);
          w.driveTo(r.id, {80, 3, 116}, false);
          vehicleStage = 2;
          std::cout << "VEHICLE PLAYTEST: driving to the upper floor through the paid ramp\n";
        }
        if (vehicleStage == 2) {
          if (car.pos.y > .8f && car.pos.y < 2.5f && !rampCaptured) {
            rampCaptured = true;
            if (!capture.empty())
              frameCapture = capture.parent_path() / (capture.stem().string() + "-ramp.ppm");
          }
          if (!w.vehicleJourneys.contains(car.id) && length(car.pos - Vec3{80, 3, 116}) < 2) {
            w.driveTo(r.id, {110, 30, 64}, true);
            vehicleStage = 3;
            std::cout << "VEHICLE PLAYTEST: ramp completed; returning to the cargo-lift landing\n";
          }
        }
        if (vehicleStage == 3) {
          if (car.freightLift != none && w.roads[car.freightLift].moving && car.pos.y > 9 &&
              car.pos.y < 22 && !liftCaptured) {
            liftCaptured = true;
            if (!capture.empty())
              frameCapture = capture.parent_path() / (capture.stem().string() + "-freight.ppm");
          }
          if (r.vehicle == none && length(car.pos - Vec3{110, 30, 64}) < 2) {
            vehicleStage = 4;
            vehicleFinishFrame = frames;
            std::cout << "VEHICLE PLAYTEST: freight ride completed and driver exited beside the "
                         "stopped car\n";
          }
        }
        app.cameraFocus = vehicleStage < 2 ? w.position(r.id) : car.pos;
        app.currentFloor = std::clamp(int(app.cameraFocus.y / 3), 0, w.config.floors - 1);
        if (vehicleStage == 4 && frames >= vehicleFinishFrame + 30) {
          if (!capture.empty())
            app.frame(dt, capture);
          break;
        }
      }
      if (playConstruction) {
        auto &w = *app.world;
        const auto &job = w.structuralWorks[constructionJob];
        Vec3 site = job.site;
        if (job.material != none && constructionStage == 0) {
          constructionStage = 1;
          std::cout << "CONSTRUCTION PLAYTEST: foreman physically collected materials "
                    << job.material << "\n";
        }
        if (job.supplied && constructionStage == 1) {
          constructionStage = 2;
          std::cout << "CONSTRUCTION PLAYTEST: materials delivered; crew working on site\n";
          if (!capture.empty())
            frameCapture = capture.parent_path() / (capture.stem().string() + "-working.ppm");
        }
        if (job.state == StructuralState::Completed && constructionStage == 2) {
          constructionStage = 3;
          constructionFinishedFrame = frames;
          std::cout << "CONSTRUCTION PLAYTEST: initial work completed\n";
          if (!capture.empty())
            frameCapture = capture.parent_path() / (capture.stem().string() + "-completed.ppm");
        }
        if ((playAngled || playSlab) && constructionStage == 3 &&
            frames >= constructionFinishedFrame + 30) {
          Id wall = job.wall, team = job.team;
          if (playSlab) {
            if (w.supportHeight(replaySlabCentre, 3.01f) != 0 ||
                w.clearPosition(replaySlabCentre) || !w.fireOpening(1, replaySlabCentre))
              throw std::runtime_error("The completed opening did not change live support");
            constructionEdit = w.proposeSlabWork(w.player, 1, replaySlab, true);
          } else
            constructionEdit = w.proposeDoorwayEdit(w.player, wall, true, 2.f, 2.5f);
          w.fundStructuralWork(w.player, constructionEdit);
          w.assignStructuralTeam(w.player, constructionEdit, team);
          if (!playSlab && !w.clearPosition({74, 0, 164}))
            throw std::runtime_error("A pending doorway edit blocked the original opening");
          std::cout << (playSlab ? "CONSTRUCTION PLAYTEST: funded an exact rebuild of the opening\n"
                                : "CONSTRUCTION PLAYTEST: funded an offset doorway edit\n");
          constructionStage = 4;
        } else if (constructionStage == 4 &&
                   w.structuralWorks[constructionEdit].state == StructuralState::Completed) {
          constructionFinishedFrame = frames;
          constructionStage = 5;
          if (!capture.empty())
            frameCapture = capture.parent_path() / (capture.stem().string() + "-edited.ppm");
        }
        app.cameraFocus = constructionStage >= 2 ? (playSlab ? replaySlabCentre : site)
                                                : w.position(2);
        app.currentFloor = std::clamp(int(app.cameraFocus.y / 3), 0, w.config.floors - 1);
        if (constructionStage == ((playAngled || playSlab) ? 5 : 3) &&
            frames >= constructionFinishedFrame + 30) {
          if (!capture.empty())
            app.frame(dt, capture);
          break;
        }
      }
      if (playAutonomy) {
        auto &w = *app.world;
        if (playStage == 0 && w.residents[w.player].route.empty()) {
          w.residents[w.player].automatic = true;
          w.residentPlans[w.player].nextShopping = w.time;
          w.schedule(w.time + .01, EventKind::Decide, w.player);
          playStage = 1;
          std::cout << "PLAYTEST: arrived on foot; enabled resident decisions\n";
        }
        for (const auto &order : w.orders)
          if (order.buyer == w.player && playStage == 1) {
            playStage = 2;
            std::cout << "PLAYTEST: purchase " << order.id
                      << " escrow=" << w.accounts[order.escrow].balance << "\n";
            if (!capture.empty())
              frameCapture = capture.parent_path() / (capture.stem().string() + "-ordered.ppm");
          }
        for (const auto &order : w.orders)
          if (order.buyer == w.player && order.state == OrderState::Delivered && playStage == 2) {
            playStage = 3;
            playHandoverFrame = frames;
            std::cout << "PLAYTEST: courier " << order.courier << " physically handed over item "
                      << order.item << "; escrow=" << w.accounts[order.escrow].balance << "\n";
            if (!capture.empty())
              frameCapture = capture.parent_path() / (capture.stem().string() + "-handover.ppm");
          }
        auto &buyer = w.residents[w.player];
        auto &plan = w.residentPlans[w.player];
        if (playStage == 3 && frames >= playHandoverFrame + 20) {
          playBusiness = w.nearestAt(w.position(w.player), FacilityKind::Water);
          auto &business = w.facilities.at(playBusiness);
          for (auto &f : w.facilities)
            f.askingPrice = f.id == playBusiness ? 50000 : 0;
          business.price = 800;
          business.duration = 1800;
          Id customer = 1;
          w.leaveQueue(customer);
          w.clockOut(customer);
          auto &visitor = w.residents[customer];
          visitor.automatic = false;
          visitor.pos = w.accessible(business.pos + Vec3{0, 0, 2.4f});
          visitor.route.clear();
          ++visitor.routeVersion;
          visitor.activity = Activity::Idle;
          visitor.task = TaskKind::None;
          w.crowd.erase(customer);
          w.joinQueue(customer, playBusiness);
          w.pay(0, buyer.account, 200000, "playtest-investment-savings");
          playInvestmentCash = w.accounts[buyer.account].balance;
          playInvestmentMoney = w.internalMoney();
          plan.nextBusiness = w.time;
          w.businessDecision(w.player);
          if (buyer.task != TaskKind::EconomicVisit || buyer.target != playBusiness ||
              business.owner == buyer.account ||
              w.accounts[buyer.account].balance != playInvestmentCash)
            throw std::runtime_error("Business visit did not start without a prepayment");
          playStage = 4;
          std::cout << "PLAYTEST: walking to inspect and buy an operating business\n";
          if (!capture.empty())
            frameCapture =
                capture.parent_path() / (capture.stem().string() + "-business-visit.ppm");
        }
        if (playStage == 4 && buyer.task != TaskKind::EconomicVisit) {
          if (w.facilities[playBusiness].owner != buyer.account ||
              plan.lastBusiness != playBusiness ||
              w.accounts[buyer.account].balance != playInvestmentCash - 50000 ||
              w.internalMoney() != playInvestmentMoney)
            throw std::runtime_error("Business visit did not settle the advertised price");
          playStage = 5;
          playHandoverFrame = frames;
          std::cout << "PLAYTEST: arrived and paid the owner; protected funds remain\n";
        }
        Id focus = playStage == 2 ? playCourier : w.player;
        if (playStage == 2)
          for (const auto &o : w.orders)
            if (o.buyer == w.player && o.courier != none && o.state != OrderState::Delivered) {
              focus = o.courier;
              break;
            }
        app.cameraFocus = w.position(focus);
        app.currentFloor = std::clamp(int(app.cameraFocus.y / 3), 0, w.config.floors - 1);
        if (playStage == 5 && frames >= playHandoverFrame + 20) {
          if (!capture.empty())
            app.frame(dt, capture);
          break;
        }
      }
      if (playBodyControl) {
        auto &w = *app.world;
        if (frames < 90 && (w.residents[0].queuedAt != bodyControlFacility ||
                            length(w.position(0) - bodyControlStart) > .001f))
          throw std::runtime_error("Stationary first-person input changed the pending service");
        if (frames == 90) {
          auto step = w.stepControlledBody(0, {0, 0, -w.walkingSpeed(0)}, dt);
          if (!step || w.residents[0].queuedAt != none ||
              length(w.position(0) - bodyControlStart) > .15f)
            throw std::runtime_error("Manual service cancellation failed continuous movement");
        }
        if (frames == 120)
          w.depart(0);
      }
      app.frame(dt, frameCapture);
      ++frames;
    }
    if (playFamily) {
      auto &w = *app.world;
      if (familyFinished < 0 || familyChild == none || w.residents.size() != 41 ||
          w.births != familyBirths + 1 || w.internalMoney() != familyMoney ||
          w.guardianOf(familyChild) != 0 || w.residents[1].alive ||
          w.lives.at(familyChild).mother != 0 || w.lives.at(familyChild).father != 1 ||
          w.accounts[w.residents[familyChild].account].balance != 0)
        throw std::runtime_error(
            "Family lifecycle failed: finished=" + std::to_string(familyFinished) + " child=" +
            std::to_string(familyChild) + " residents=" + std::to_string(w.residents.size()) +
            " births=" + std::to_string(w.births) +
            " expected=" + std::to_string(familyBirths + 1) + " due=" +
            std::to_string(w.lives.at(0).pregnantUntil) + " time=" + std::to_string(w.time) +
            " money_delta=" + std::to_string(w.internalMoney() - familyMoney));
      std::cout << "FAMILY PLAYTEST PASS: physical consent; scheduled newborn with parents and "
                    "localized names; save/reload without duplicate birth; a guardian walked with "
                    "the child to a staffed kitchen and paid for one meal; death vacated "
                    "guardianship and the other parent accepted in person; family panels\n";
    }
    if (playCoord) {
      auto &w = *app.world;
      const auto &request = w.householdSupplies[coordRequest];
      if (coordFinished < 0 || coordMaxStep > 2 || w.internalMoney() != coordMoney ||
          w.accounts[w.residents[0].account].balance != coordCash - request.spent ||
          w.accounts[w.residents[1].account].balance != coordPatientCash ||
          !w.householdItemClaims.empty())
        throw std::runtime_error(
            "Household support failed: finished=" + std::to_string(coordFinished) +
            " step=" + std::to_string(coordMaxStep) +
            " state=" + std::to_string(int(request.state)) + " reason=" + request.reason +
            " buyer=" + std::to_string(request.buyer) + " order=" + std::to_string(request.order) +
            " helper=" + std::to_string(int(w.residents[0].activity)) + "/" +
            std::to_string(int(w.residents[0].task)) + " time=" + std::to_string(w.time) +
            " cash=" + std::to_string(w.accounts[w.residents[0].account].balance - coordCash) +
            " spent=" + std::to_string(request.spent) +
            " total=" + std::to_string(w.internalMoney() - coordMoney));
      std::cout << "COORD PLAYTEST PASS: real vendor/courier/meeting/owned consumption; private "
                   "wallets and conserved escrow; saved state and localized support UI; max step "
                << coordMaxStep << " m\n";
    }
    if (playDaily) {
      auto &w = *app.world;
      if (dailyFinished < 0 || dailyMaxStep > 2 || w.internalMoney() != dailyMoney ||
          w.accounts[w.operatingAccount(dailyWater)].balance != dailyOwnerCash + 30)
        throw std::runtime_error(
            "Daily plan failed: completed=" + std::to_string(dailyFinished) + " step=" +
            std::to_string(dailyMaxStep) + " meal=" + std::to_string(w.items[dailyMeal].consumed) +
            " outfit=" + std::to_string(w.residents[0].outfit) + "/" + std::to_string(dailySpare) +
            " cash=" + std::to_string(w.accounts[w.residents[0].account].balance - dailyCash) +
            " owner=" +
            std::to_string(w.accounts[w.operatingAccount(dailyWater)].balance - dailyOwnerCash) +
            " total=" + std::to_string(w.internalMoney() - dailyMoney));
      std::cout << "DAILY PLAN PLAYTEST PASS: meal/clothing/water, continuous movement, real "
                   "payment, localized plan and reload; max step "
                << dailyMaxStep << " m\n";
    }
    if (playHistory) {
      auto &w = *app.world;
      w.validate();
      if (historyStage != 2 || historyMaxStep > 2 || w.internalMoney() != historyMoney ||
          w.accounts[w.residents[4].account].balance != historyCash - 100 ||
          w.accounts[w.operatingAccount(historyTerminal)].balance != historyOwnerCash + 100)
        throw std::runtime_error("Social milestone replay failed conservation or actual access");
      std::cout
          << "HISTORY PLAYTEST PASS: actual friendship changes aid; hidden crime stays private; "
             "real walking/payment/delivery; archive recall, death and reload retain identities; "
             "max step "
          << historyMaxStep << " m\n";
    }
    if (playChoices) {
      auto &w = *app.world;
      w.validate();
      if (choiceFinish < 0 || choiceMaxStep > 2 || w.items[choiceGift].carrier != 1 ||
          w.items[choiceGift].owner != w.residents[1].account || w.internalMoney() != choiceMoney ||
          w.socialChoices[2].back().willing || !w.socialChoices[0].back().willing)
        throw std::runtime_error(
            "Personality/relationship choices did not cause real conserved actions");
      std::cout
          << "CHOICES PLAYTEST PASS: selfish refusal, autonomous household choice, continuous "
             "walking, actual spare meal handover, recipient consent and localized reasons; max "
             "step "
          << choiceMaxStep << " m\n";
    }
    if (playInformation) {
      auto &w = *app.world;
      w.validate();
      if (informationStage != 2 || informationMaxStep > 2 ||
          w.accounts[w.residents[1].account].balance != informationBalance - 100 ||
          w.accounts[w.operatingAccount(informationTerminal)].balance !=
              informationOwnerBalance + 100)
        throw std::runtime_error("Information playthrough failed continuous travel or payment");
      std::cout << "INFORMATION PLAYTEST PASS: queued offline, real terminal approach, paid owner, "
                   "received once, retained source/time, walked to reported service; max step "
                << informationMaxStep << " m\n";
    }
    if (playBodyControl) {
      auto &w = *app.world;
      w.validate();
      if (frames < 180 || w.residents[0].present || w.gameOver || w.physicsController != none)
        throw std::runtime_error("Body-control transition regression did not complete");
      std::cout << "BODY CONTROL PLAYTEST PASS: pending service safely waited, real walking "
                   "cancelled it once, departed inspection remained usable\n";
    }
    if (verifyFeedback) {
      if (app.pickupFrames == 0 || app.bodyFrames == 0)
        throw std::runtime_error(
            "Pickup/body presentation failed: " + std::to_string(app.pickupFrames) + " / " +
            std::to_string(app.bodyFrames));
      if (app.audio.available() &&
          (app.audio.framesWritten() < 480 || app.audioFootstepFrames == 0))
        throw std::runtime_error("Native audio output or moving-source feedback did not run");
      std::cout << "FEEDBACK PLAYTEST PASS: pickup frames " << app.pickupFrames
                << ", rigged body frames " << app.bodyFrames << ", footstep frames "
                << app.audioFootstepFrames << ", output frames " << app.audio.framesWritten()
                << "\n";
    }
    if (playEstates) {
      auto &w = *app.world;
      w.validate();
      if (estateStage != 3 || estateMaxStep > 2 || !w.estates[testEstate].accepted ||
          w.items[testInheritance].owner != w.residents[2].account ||
          w.items[testInheritance].carrier != 2 ||
          w.housing[testTenancy].owner != w.residents[2].account ||
          w.housing[testTenancy].tenant != 3)
        throw std::runtime_error(
            "Estate playthrough failed physical collection, accepted title or tenant protection");
      std::cout << "ESTATE PLAYTEST PASS: accepted cash, preserved tenant, real ownership and "
                   "walking collection; max step "
                << estateMaxStep << "\n";
    }
    if (playCrew) {
      auto &w = *app.world;
      w.validate();
      bool paid = false;
      const auto &job = w.projects[crewJob];
      const auto &facility = w.facilities[job.facility];
      for (const auto &entry : w.ledger)
        if (entry.reason == "construction-crew-wage" && entry.to == w.residents[3].account &&
            entry.amount > 0)
          paid = true;
      if (crewFinish < 0 || !crewCaptured || !paid || crewMaxStep > 2 ||
          !job.materialsDelivered || !w.items[job.materialItem].consumed ||
          w.accounts[job.escrow].balance != 0 || !w.operational(facility.id) ||
          facility.owner != w.residents[0].account || facility.manager != 0 ||
          facility.owner == w.residents[2].account) {
        std::cerr << "CREW PLAYTEST: state=" << int(job.state) << " remaining=" << job.remaining
                  << " supplied=" << job.materialsDelivered << " lead=" << job.worker
                  << " lead activity=" << int(w.residents[2].activity)
                  << " lead distance=" << length(w.position(2) - facility.pos)
                  << " helper paid=" << paid << " max step=" << crewMaxStep
                  << " blocked=" << job.blocked << " availability=" << w.availability(facility.id)
                  << " owner=" << facility.owner << " manager=" << facility.manager << '\n';
        throw std::runtime_error(
            "Physical crew contract failed supplies, wages, final inspection or title for the payer");
      }
      std::cout << "CREW PLAYTEST PASS: physical workshop staffing, supplies, paid assistance, "
                   "continuous movement, lead inspection and usable property for the payer; max step "
                << crewMaxStep << "\n";
    }
    if (playStorage) {
      auto &w = *app.world;
      w.validate();
      if (pantryStage != 3 || w.orders[pantryOrder].state != OrderState::Delivered ||
          w.items[w.orders[pantryOrder].item].storedAt != none ||
          !w.storageLeases[pantryLease].items.empty() ||
          w.accounts[w.orders[pantryOrder].escrow].balance != 0)
        throw std::runtime_error(
            "Physical purchase, locker deposit and household collection did not complete");
      std::cout << "STORAGE PLAYTEST PASS: paid lease, vendor attendance, real courier, shared "
                   "deposit and physical household collection\n";
    }
    if (playLife) {
      auto &w = *app.world;
      w.validate();
      if (lifeStage != 2 || w.items[lifeGift].carrier != 1 ||
          w.householdOf(0) != w.householdOf(1) || w.education[0].lessons[0] != 1 ||
          w.jobSkill(0, Role::Programmer) < .039f || lifeMaxStep > 2)
        throw std::runtime_error(
            "Household/class playthrough failed physical handover or attended learning");
      std::cout << "LIFE PLAYTEST PASS: physical household aid, actual teacher commute, paid "
                   "lesson, exercises and continuous movement; max step "
                << lifeMaxStep << " m\n";
    }
    if (playRescue) {
      auto &w = *app.world;
      w.validate();
      if (rescueStage != 2 || w.custodyRecords[1].active || w.custodyRecords[1].cuffed ||
          !w.hasWarrant(1))
        throw std::runtime_error(
            "Prison rescue did not free actual restraints with escape consequences");
      std::cout << "RESCUE PLAYTEST PASS: actual approach, timed tool use, freed prisoner and "
                   "retained wanted consequences\n";
    }
    if (playChimney) {
      auto &w = *app.world;
      w.validate();
      if (chimneyFinish < 0 || chimneyMaxStep > 1 || !w.residents[0].alive ||
          w.accounts[w.freight[chimneyShipment].escrow].balance != 0)
        throw std::runtime_error("Vertical fire/smoke/cargo evacuation workflow incomplete");
      std::cout << "CHIMNEY PLAYTEST PASS: delayed upper ignition, persistent rising smoke, paid "
                   "import loss, continuous evacuation; max step "
                << chimneyMaxStep << "\n";
    }
    if (playFire) {
      auto &w = *app.world;
      w.validate();
      if (fireFinish < 0 || !w.activeFires.contains(spreadTarget) ||
          w.items[burntItem].durability > 0)
        throw std::runtime_error("Fire did not spread or damage physical property");
      std::cout << "FIRE PLAYTEST PASS: progressive exposed-business ignition, ruined possession, "
                   "rendered flames and smoke\n";
    }
    if (playAutonomy) {
      app.world->validate();
      if (playStage != 5) {
        for (const auto &o : app.world->orders)
          if (o.buyer == app.world->player) {
            std::cout << "PLAYTEST TRACE order=" << o.id << " state=" << int(o.state)
                      << " courier=" << o.courier << "\n";
            if (o.courier != none) {
              const auto &r = app.world->residents[o.courier];
              auto p = app.world->position(r.id);
              std::cout << "PLAYTEST TRACE activity=" << int(r.activity) << " task=" << int(r.task)
                        << " position=" << p.x << "," << p.y << "," << p.z
                        << " route=" << r.route.size() << " hunger=" << r.hunger
                        << " thirst=" << r.thirst << " carrying=" << r.carrying << "\n";
            }
          }
        if (!capture.empty())
          app.world->save(capture.string() + ".mdsave");
        throw std::runtime_error("Autonomy playthrough did not finish delivery and business visit");
      }
      std::cout << "PLAYTEST PASS: walking, budgeted checkout, real courier delivery, on-site "
                   "business purchase, live UI and conserved state\n";
    }
    if (playQueueFlow) {
      app.world->validate();
      if (flowFinish < 0 || flowCleared < 12 || flowLargestStep > 2) {
        const auto &w = *app.world;
        const auto &clerk = w.residents[226];
        auto p = w.position(226);
        std::cerr << "FLOW STATE: time=" << w.time << " activity=" << int(clerk.activity)
                  << " role=" << int(clerk.role) << " age=" << clerk.age
                  << " target=" << clerk.target << " task=" << int(clerk.task)
                  << " position=" << p.x << "," << p.y << "," << p.z
                  << " thirst=" << clerk.thirst << " hunger=" << clerk.hunger
                  << " cleared=" << flowCleared << " step=" << flowLargestStep
                  << " finish=" << flowFinish << " frames=" << frames << "\n";
        throw std::runtime_error("Saved crowd did not recover through real continuous movement");
      }
      std::cout << "FLOW PLAYTEST PASS: unchanged legacy crowd recovered; original clerk at work, "
                << flowCleared << " customers clear, largest clerk step " << flowLargestStep
                << " m\n";
    }
    if (playDiscovery) {
      auto &w = *app.world;
      const auto &c = w.incidents[discoveryCase];
      w.validate();
      if (discoveryFinish < 0 || !c.reported || !c.sceneLocated || c.scene.y != 3 || c.pos.y != 0 ||
          c.suspect != none || w.hasWarrant(2))
        throw std::runtime_error("Body discovery leaked identity or the hidden original scene");
      std::cout << "DISCOVERY PLAYTEST PASS: physical approach, body-only report, correct found "
                   "floor and no fabricated warrant\n";
    }
    if (playCrowd) {
      app.world->validate();
      if (frames < 120 || crowdCameraStep > .015f || crowdBodyDrift > .10f)
        throw std::runtime_error("Jammed first-person view remained unstable");
      std::cout << "CROWD PLAYTEST PASS: continuous manual running input remained blocked by real "
                   "people; maximum settled camera step "
                << crowdCameraStep << " m, total body drift " << crowdBodyDrift << " m\n";
    }
    if (playSecurity) {
      auto &w = *app.world;
      w.validate();
      if (verifyCustodyControl && !custodyInteractionVerified)
        throw std::runtime_error("Real escort/cell interaction was not exercised");
      if (lawStage != 3 || w.items[lawItem].carrier != 0 || lawReceipt == none ||
          !w.evidenceReceipts[lawReceipt].claimed || w.residents[1].activity != Activity::Jailed) {
        if (!capture.empty())
          w.save(capture.string() + ".mdsave");
        std::cerr << "SECURITY TRACE: stage " << lawStage << " time " << w.time << " guard "
                  << int(w.residents[2].activity) << " task " << int(w.residents[2].task)
                  << " route " << w.residents[2].route.size() << " suspect "
                  << int(w.residents[1].activity) << " victim " << int(w.residents[0].activity)
                  << "\n";
        throw std::runtime_error("Security playthrough failed to complete a physical "
                                 "investigation, escort and property claim");
      }
      std::cout << "SECURITY PLAYTEST PASS: witnessed robbery, credible report, real officer "
                   "travel, seizure, cross-floor escort, jail intake and owner collection\n";
    }
    if (playCompany) {
      auto &w = *app.world;
      w.validate();
      if (capitalStage != 3 || w.officeOrders[capitalOrder].quality < 99 ||
          w.heldShares(w.player, w.shareOffers[capitalOffer].company) < 100)
        throw std::runtime_error(
            "Company playthrough did not complete real office/investment/expansion work");
      std::cout << "COMPANY PLAYTEST PASS: real home-to-work travel, paid attendance, client "
                   "submission, share purchase, dividend and funded workspace expansion\n";
    }
    if (playVehicles) {
      auto &w = *app.world;
      w.validate();
      if (vehicleStage != 4 || !rampCaptured || !liftCaptured) {
        if (!capture.empty())
          w.save(capture.string() + ".mdsave");
        throw std::runtime_error("Vehicle playthrough did not complete real road/lift travel");
      }
      std::cout << "VEHICLE PLAYTEST PASS: real walking, purchase, ramp traversal, fuel/tolls, "
                   "cargo boarding/motion/unloading and safe exit\n";
    }
    if (playConstruction) {
      auto &w = *app.world;
      w.validate();
      const auto &job = w.structuralWorks[constructionJob];
      bool passed = constructionStage == ((playAngled || playSlab) ? 5 : 3) &&
                    w.accounts[job.escrow].balance == 0;
      if (passed && playSlab)
        passed = w.floorPlans[1].openings.empty() && w.clearPosition(replaySlabCentre) &&
                 w.supportHeight(replaySlabCentre, 3.01f) == 3;
      else if (passed) {
        const auto &wall = w.interiorWalls[job.wall];
        Vec3 opening = (wall.a + wall.b) * .5f + normalized(wall.b - wall.a) * wall.doorOffset;
        passed = wall.active && w.clearPosition(opening) &&
                 !w.clearPosition({71, 0, playAngled ? 161.f : 160.f}) &&
                 (!playAngled || (wall.doorOffset == 2.5f && !w.clearPosition({74, 0, 164})));
      }
      if (passed && constructionEdit != none)
        passed = w.accounts[w.structuralWorks[constructionEdit].escrow].balance == 0;
      if (!passed) {
        if (!capture.empty())
          w.save(capture.string() + ".mdsave");
        throw std::runtime_error("Construction playthrough did not complete physical work");
      }
      std::cout << "CONSTRUCTION PLAYTEST PASS: real walking, material collection/delivery, "
                   "paid crew work and "
                << (playSlab   ? "a cut and rebuilt intermediate slab\n"
                    : playAngled ? "a walkable doorway moved by a paid in-place edit\n"
                                 : "a rendered partition with a walkable doorway\n");
    }
    std::cout << "Render loop seconds: " << glfwGetTime() - renderStart << "\n";
    std::cout << "CPU scene build seconds: " << app.sceneBuildSeconds << "\n";
    std::cout << "GPU floor instances: " << app.renderer->instanceCount() << "\n";
    std::cout << "GPU skinned vertices: " << app.renderer->skinnedVertexCount() << "\n";
    std::cout << "Rendered " << frames << " frames\n";
  } catch (...) {
    glfwDestroyWindow(window);
    glfwTerminate();
    throw;
  }
  glfwDestroyWindow(window);
  glfwTerminate();
  return result;
}
} // namespace mega
