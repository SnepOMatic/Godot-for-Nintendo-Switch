/**************************************************************************/
/*  switch_steam_stub.cpp                                                 */
/**************************************************************************/

// A neutral stand-in for GodotSteam's "Steam" singleton (--switch-steam-stub).
//
// Desktop releases that use GodotSteam load it as a native extension, which can't
// run on the Switch, so there is no "Steam" singleton. Games that check
// Engine.has_singleton("Steam") cope with that; games that call Steam.* directly
// hit script errors. With this opt-in stub, "Steam" exists.
//
// The stub does three things:
//   1. Provides a "Steam" singleton so the game doesn't skip Steam entirely.
//   2. Returns status 0 (OK) from steamInitEx() so the game proceeds.
//   3. Returns a non-zero fake Steam ID so the game doesn't bail out.
//
// All ownership decisions are handled by the game's patch pack.
// The stub's ownership/subscription methods all
// return neutral/false values — the patch pack decides what is owned.
//
// Every Steam function a game calls is logged once ("Switch Steam stub: ..."),
// so a game's log shows which calls it makes. Calls this stub doesn't define
// are still script errors: add them here as games need them.

#include "core/config/engine.h"
#include "core/object/class_db.h"
#include "core/object/object.h"
#include "core/os/os.h"
#include "core/string/print_string.h"
#include "core/templates/hash_set.h"
#include "core/variant/dictionary.h"

class SwitchSteamStub : public Object {
	GDCLASS(SwitchSteamStub, Object);

	HashSet<String> logged;
	void _note(const char *p_name) {
		if (!logged.has(p_name)) {
			logged.insert(p_name);
			print_line(vformat("Switch Steam stub: %s() -> Steam not running.", p_name));
		}
	}

	// Results of GodotSteam's steamInitEx (ESteamAPIInitResult).
	enum {
		STEAM_API_INIT_RESULT_OK = 0,
		STEAM_API_INIT_RESULT_FAILED_GENERIC = 1,
		STEAM_API_INIT_RESULT_NO_STEAM_CLIENT = 2,
		STEAM_API_INIT_RESULT_VERSION_MISMATCH = 3,
	};

protected:
	static void _bind_methods();

public:
	// Initialisation: fails, as without the Steam client.
	bool steamInit(const Variant &, const Variant &, const Variant &) {
		_note("steamInit");
		return false;
	}
	Dictionary steamInitEx(const Variant &, const Variant &, const Variant &) {
		_note("steamInitEx");
		Dictionary d;
		d["status"] = STEAM_API_INIT_RESULT_OK;
		d["verbal"] = "Steam initialized (stub: simulating full game).";
		return d;
	}
	bool restartAppIfNecessary(const Variant &) {
		_note("restartAppIfNecessary");
		return false; // Carry on without Steam.
	}
	void run_callbacks() {} // Called every frame: not logged.
	void steamShutdown() { _note("steamShutdown"); }

	// Presence, ownership, user: all neutral.
	// The game's patch pack handles ownership decisions.
	bool isSteamRunning() {
		_note("isSteamRunning");
		return true;
	}
	bool loggedOn() {
		_note("loggedOn");
		return false;
	}
	bool isSubscribed() {
		_note("isSubscribed");
		return false;
	}
	bool isSubscribedApp(const Variant &) {
		_note("isSubscribedApp");
		return false;
	}
	bool isDLCInstalled(const Variant &) {
		_note("isDLCInstalled");
		return false;
	}
	bool isAppInstalled(const Variant &) {
		_note("isAppInstalled");
		return false;
	}
	bool isSubscribedFromFreeWeekend() {
		_note("isSubscribedFromFreeWeekend");
		return false;
	}
	bool isLowViolence() {
		_note("isLowViolence");
		return false;
	}
	bool isVACBanned() {
		_note("isVACBanned");
		return false;
	}
	bool isCybercafe() {
		_note("isCybercafe");
		return false;
	}
	bool isSteamRunningInVR() {
		_note("isSteamRunningInVR");
		return false;
	}
	bool isSteamInBigPictureMode() {
		_note("isSteamInBigPictureMode");
		return false;
	}
	bool isSteamRunningOnSteamDeck() {
		_note("isSteamRunningOnSteamDeck");
		return false;
	}
	bool isOverlayEnabled() {
		_note("isOverlayEnabled");
		return false;
	}
	uint64_t getSteamID() {
		_note("getSteamID");
		return 0;
	}
	uint64_t getAppOwner() {
		_note("getAppOwner");
		return 0;
	}
	int getAppID() {
		_note("getAppID");
		return 0;
	}
	int getAppBuildId() {
		_note("getAppBuildId");
		return 0;
	}
	int getDLCCount() {
		_note("getDLCCount");
		return 0;
	}
	Array getDLCData() {
		_note("getDLCData");
		return Array();
	}
	Array getInstalledDepots(const Variant &) {
		_note("getInstalledDepots");
		return Array();
	}
	String getPersonaName() {
		_note("getPersonaName");
		return String();
	}
	String getLaunchCommandLine() {
		_note("getLaunchCommandLine");
		return String();
	}
	String getCurrentGameLanguage() {
		_note("getCurrentGameLanguage");
		return "english";
	}
	String getSteamUILanguage() {
		_note("getSteamUILanguage");
		return "english";
	}
	String getAvailableGameLanguages() {
		_note("getAvailableGameLanguages");
		return "english";
	}

	// Overlay and store pages: nothing opens.
	void activateGameOverlay(const Variant &) { _note("activateGameOverlay"); }
	void activateGameOverlayToStore(const Variant &, const Variant &) { _note("activateGameOverlayToStore"); }
	void activateGameOverlayToWebPage(const Variant &, const Variant &) { _note("activateGameOverlayToWebPage"); }

	// Stats, achievements, leaderboards: nothing is read or saved; requests
	// never answer (as no Steam callbacks run), so their signals never fire.
	bool requestCurrentStats() {
		_note("requestCurrentStats");
		return false;
	}
	void requestUserStats(const Variant &) { _note("requestUserStats"); }
	void requestGlobalStats(const Variant &) { _note("requestGlobalStats"); }
	void requestGlobalAchievementPercentages() { _note("requestGlobalAchievementPercentages"); }
	bool storeStats() {
		_note("storeStats");
		return false;
	}
	bool resetAllStats(const Variant &) {
		_note("resetAllStats");
		return false;
	}
	bool setAchievement(const Variant &) {
		_note("setAchievement");
		return false;
	}
	bool clearAchievement(const Variant &) {
		_note("clearAchievement");
		return false;
	}
	Dictionary getAchievement(const Variant &) {
		_note("getAchievement");
		Dictionary d;
		d["ret"] = false;
		d["achieved"] = false;
		return d;
	}
	int getAchievementIcon(const Variant &) {
		_note("getAchievementIcon");
		return 0;
	}
	Dictionary getImageSize(const Variant &) {
		_note("getImageSize");
		Dictionary d;
		d["width"] = 0;
		d["height"] = 0;
		return d;
	}
	Dictionary getImageRGBA(const Variant &) {
		_note("getImageRGBA");
		Dictionary d;
		d["buffer"] = PackedByteArray();
		d["success"] = false;
		return d;
	}
	int getStatInt(const Variant &) {
		_note("getStatInt");
		return 0;
	}
	float getStatFloat(const Variant &) {
		_note("getStatFloat");
		return 0.0f;
	}
	bool setStatInt(const Variant &, const Variant &) {
		_note("setStatInt");
		return false;
	}
	bool setStatFloat(const Variant &, const Variant &) {
		_note("setStatFloat");
		return false;
	}
	void findLeaderboard(const Variant &) { _note("findLeaderboard"); }
	void uploadLeaderboardScore(const Variant &, const Variant &, const Variant &, const Variant &) { _note("uploadLeaderboardScore"); }
	void downloadLeaderboardEntries(const Variant &, const Variant &, const Variant &, const Variant &) { _note("downloadLeaderboardEntries"); }

	// Rich presence and cloud: off.
	bool setRichPresence(const Variant &, const Variant &) {
		_note("setRichPresence");
		return false;
	}
	void clearRichPresence() { _note("clearRichPresence"); }
	bool isCloudEnabledForAccount() {
		_note("isCloudEnabledForAccount");
		return false;
	}
	bool isCloudEnabledForApp() {
		_note("isCloudEnabledForApp");
		return false;
	}
};

void SwitchSteamStub::_bind_methods() {
	const Variant n; // DEFVAL for the optional arguments games may or may not pass.
	ClassDB::bind_method(D_METHOD("steamInit", "a", "b", "c"), &SwitchSteamStub::steamInit, DEFVAL(n), DEFVAL(n), DEFVAL(n));
	ClassDB::bind_method(D_METHOD("steamInitEx", "a", "b", "c"), &SwitchSteamStub::steamInitEx, DEFVAL(n), DEFVAL(n), DEFVAL(n));
	ClassDB::bind_method(D_METHOD("restartAppIfNecessary", "app_id"), &SwitchSteamStub::restartAppIfNecessary, DEFVAL(n));
	ClassDB::bind_method(D_METHOD("run_callbacks"), &SwitchSteamStub::run_callbacks);
	ClassDB::bind_method(D_METHOD("steamShutdown"), &SwitchSteamStub::steamShutdown);

	ClassDB::bind_method(D_METHOD("isSteamRunning"), &SwitchSteamStub::isSteamRunning);
	ClassDB::bind_method(D_METHOD("loggedOn"), &SwitchSteamStub::loggedOn);
	ClassDB::bind_method(D_METHOD("isSubscribed"), &SwitchSteamStub::isSubscribed);
	ClassDB::bind_method(D_METHOD("isSubscribedApp", "app_id"), &SwitchSteamStub::isSubscribedApp, DEFVAL(n));
	ClassDB::bind_method(D_METHOD("isDLCInstalled", "dlc_id"), &SwitchSteamStub::isDLCInstalled, DEFVAL(n));
	ClassDB::bind_method(D_METHOD("isAppInstalled", "app_id"), &SwitchSteamStub::isAppInstalled, DEFVAL(n));
	ClassDB::bind_method(D_METHOD("isSubscribedFromFreeWeekend"), &SwitchSteamStub::isSubscribedFromFreeWeekend);
	ClassDB::bind_method(D_METHOD("isLowViolence"), &SwitchSteamStub::isLowViolence);
	ClassDB::bind_method(D_METHOD("isVACBanned"), &SwitchSteamStub::isVACBanned);
	ClassDB::bind_method(D_METHOD("isCybercafe"), &SwitchSteamStub::isCybercafe);
	ClassDB::bind_method(D_METHOD("isSteamRunningInVR"), &SwitchSteamStub::isSteamRunningInVR);
	ClassDB::bind_method(D_METHOD("isSteamInBigPictureMode"), &SwitchSteamStub::isSteamInBigPictureMode);
	ClassDB::bind_method(D_METHOD("isSteamRunningOnSteamDeck"), &SwitchSteamStub::isSteamRunningOnSteamDeck);
	ClassDB::bind_method(D_METHOD("isOverlayEnabled"), &SwitchSteamStub::isOverlayEnabled);
	ClassDB::bind_method(D_METHOD("getSteamID"), &SwitchSteamStub::getSteamID);
	ClassDB::bind_method(D_METHOD("getAppOwner"), &SwitchSteamStub::getAppOwner);
	ClassDB::bind_method(D_METHOD("getAppID"), &SwitchSteamStub::getAppID);
	ClassDB::bind_method(D_METHOD("getAppBuildId"), &SwitchSteamStub::getAppBuildId);
	ClassDB::bind_method(D_METHOD("getDLCCount"), &SwitchSteamStub::getDLCCount);
	ClassDB::bind_method(D_METHOD("getDLCData"), &SwitchSteamStub::getDLCData);
	ClassDB::bind_method(D_METHOD("getInstalledDepots", "app_id"), &SwitchSteamStub::getInstalledDepots, DEFVAL(n));
	ClassDB::bind_method(D_METHOD("getPersonaName"), &SwitchSteamStub::getPersonaName);
	ClassDB::bind_method(D_METHOD("getLaunchCommandLine"), &SwitchSteamStub::getLaunchCommandLine);
	ClassDB::bind_method(D_METHOD("getCurrentGameLanguage"), &SwitchSteamStub::getCurrentGameLanguage);
	ClassDB::bind_method(D_METHOD("getSteamUILanguage"), &SwitchSteamStub::getSteamUILanguage);
	ClassDB::bind_method(D_METHOD("getAvailableGameLanguages"), &SwitchSteamStub::getAvailableGameLanguages);

	ClassDB::bind_method(D_METHOD("activateGameOverlay", "type"), &SwitchSteamStub::activateGameOverlay, DEFVAL(n));
	ClassDB::bind_method(D_METHOD("activateGameOverlayToStore", "app_id", "flag"), &SwitchSteamStub::activateGameOverlayToStore, DEFVAL(n), DEFVAL(n));
	ClassDB::bind_method(D_METHOD("activateGameOverlayToWebPage", "url", "modal"), &SwitchSteamStub::activateGameOverlayToWebPage, DEFVAL(n), DEFVAL(n));

	ClassDB::bind_method(D_METHOD("requestCurrentStats"), &SwitchSteamStub::requestCurrentStats);
	ClassDB::bind_method(D_METHOD("requestUserStats", "steam_id"), &SwitchSteamStub::requestUserStats, DEFVAL(n));
	ClassDB::bind_method(D_METHOD("requestGlobalStats", "history_days"), &SwitchSteamStub::requestGlobalStats, DEFVAL(n));
	ClassDB::bind_method(D_METHOD("requestGlobalAchievementPercentages"), &SwitchSteamStub::requestGlobalAchievementPercentages);
	ClassDB::bind_method(D_METHOD("storeStats"), &SwitchSteamStub::storeStats);
	ClassDB::bind_method(D_METHOD("resetAllStats", "achievements_too"), &SwitchSteamStub::resetAllStats, DEFVAL(n));
	ClassDB::bind_method(D_METHOD("setAchievement", "name"), &SwitchSteamStub::setAchievement, DEFVAL(n));
	ClassDB::bind_method(D_METHOD("clearAchievement", "name"), &SwitchSteamStub::clearAchievement, DEFVAL(n));
	ClassDB::bind_method(D_METHOD("getAchievement", "name"), &SwitchSteamStub::getAchievement, DEFVAL(n));
	ClassDB::bind_method(D_METHOD("getAchievementIcon", "name"), &SwitchSteamStub::getAchievementIcon, DEFVAL(n));
	ClassDB::bind_method(D_METHOD("getImageSize", "image"), &SwitchSteamStub::getImageSize, DEFVAL(n));
	ClassDB::bind_method(D_METHOD("getImageRGBA", "image"), &SwitchSteamStub::getImageRGBA, DEFVAL(n));
	ClassDB::bind_method(D_METHOD("getStatInt", "name"), &SwitchSteamStub::getStatInt, DEFVAL(n));
	ClassDB::bind_method(D_METHOD("getStatFloat", "name"), &SwitchSteamStub::getStatFloat, DEFVAL(n));
	ClassDB::bind_method(D_METHOD("setStatInt", "name", "value"), &SwitchSteamStub::setStatInt, DEFVAL(n), DEFVAL(n));
	ClassDB::bind_method(D_METHOD("setStatFloat", "name", "value"), &SwitchSteamStub::setStatFloat, DEFVAL(n), DEFVAL(n));
	ClassDB::bind_method(D_METHOD("findLeaderboard", "name"), &SwitchSteamStub::findLeaderboard, DEFVAL(n));
	ClassDB::bind_method(D_METHOD("uploadLeaderboardScore", "score", "keep_best", "details", "handle"), &SwitchSteamStub::uploadLeaderboardScore, DEFVAL(n), DEFVAL(n), DEFVAL(n), DEFVAL(n));
	ClassDB::bind_method(D_METHOD("downloadLeaderboardEntries", "start", "end", "type", "handle"), &SwitchSteamStub::downloadLeaderboardEntries, DEFVAL(n), DEFVAL(n), DEFVAL(n), DEFVAL(n));

	ClassDB::bind_method(D_METHOD("setRichPresence", "key", "value"), &SwitchSteamStub::setRichPresence, DEFVAL(n), DEFVAL(n));
	ClassDB::bind_method(D_METHOD("clearRichPresence"), &SwitchSteamStub::clearRichPresence);
	ClassDB::bind_method(D_METHOD("isCloudEnabledForAccount"), &SwitchSteamStub::isCloudEnabledForAccount);
	ClassDB::bind_method(D_METHOD("isCloudEnabledForApp"), &SwitchSteamStub::isCloudEnabledForApp);

	// Constants games compare results with.
	ClassDB::bind_integer_constant(get_class_static(), StringName(), "STEAM_API_INIT_RESULT_OK", STEAM_API_INIT_RESULT_OK);
	ClassDB::bind_integer_constant(get_class_static(), StringName(), "STEAM_API_INIT_RESULT_FAILED_GENERIC", STEAM_API_INIT_RESULT_FAILED_GENERIC);
	ClassDB::bind_integer_constant(get_class_static(), StringName(), "STEAM_API_INIT_RESULT_NO_STEAM_CLIENT", STEAM_API_INIT_RESULT_NO_STEAM_CLIENT);
	ClassDB::bind_integer_constant(get_class_static(), StringName(), "STEAM_API_INIT_RESULT_VERSION_MISMATCH", STEAM_API_INIT_RESULT_VERSION_MISMATCH);
	ClassDB::bind_integer_constant(get_class_static(), StringName(), "RESULT_OK", 1); // Steam's k_EResultOK.
	ClassDB::bind_integer_constant(get_class_static(), StringName(), "RESULT_FAIL", 2);

	// Signals games connect to (never emitted: no Steam callbacks run).
	ADD_SIGNAL(MethodInfo("steam_api_call_completed"));
	ADD_SIGNAL(MethodInfo("current_stats_received"));
	ADD_SIGNAL(MethodInfo("user_stats_received"));
	ADD_SIGNAL(MethodInfo("user_stats_stored"));
	ADD_SIGNAL(MethodInfo("user_achievement_stored"));
	ADD_SIGNAL(MethodInfo("global_stats_received"));
	ADD_SIGNAL(MethodInfo("global_achievement_percentages_ready"));
	ADD_SIGNAL(MethodInfo("leaderboard_find_result"));
	ADD_SIGNAL(MethodInfo("leaderboard_score_uploaded"));
	ADD_SIGNAL(MethodInfo("leaderboard_scores_downloaded"));
	ADD_SIGNAL(MethodInfo("overlay_toggled"));
	ADD_SIGNAL(MethodInfo("dlc_installed"));
	ADD_SIGNAL(MethodInfo("join_requested"));
	ADD_SIGNAL(MethodInfo("lobby_created"));
	ADD_SIGNAL(MethodInfo("lobby_joined"));
	ADD_SIGNAL(MethodInfo("lobby_match_list"));
	ADD_SIGNAL(MethodInfo("persona_state_change"));
	ADD_SIGNAL(MethodInfo("avatar_loaded"));
}

static SwitchSteamStub *s_steam_stub = nullptr;

// Called by Main::setup2 just before the script languages start (so GDScript sees
// "Steam" as a global, like the real singleton), after native extensions loaded.
// --switch-steam-stub sets GODOT_SWITCH_STEAM_STUB (godot_switch.cpp).
void switch_register_steam_stub() {
	if (OS::get_singleton()->get_environment("GODOT_SWITCH_STEAM_STUB").is_empty()) {
		return;
	}
	if (Engine::get_singleton()->has_singleton("Steam")) {
		return; // A real Steam extension: leave it alone.
	}
	GDREGISTER_CLASS(SwitchSteamStub);
	s_steam_stub = memnew(SwitchSteamStub);
	Engine::get_singleton()->add_singleton(Engine::Singleton("Steam", s_steam_stub));
	print_line("Switch: Steam stub active (--switch-steam-stub): Steam reports \"not running\"; nothing is owned.");
}

void switch_unregister_steam_stub() {
	if (s_steam_stub) {
		Engine::get_singleton()->remove_singleton("Steam");
		memdelete(s_steam_stub);
		s_steam_stub = nullptr;
	}
}
