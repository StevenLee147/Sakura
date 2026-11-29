// tests/test_v310_roaming_auth_resilience.cpp — v3.1.0 Roaming Credential Vault, Remember-Password & BootstrapSession unit tests

#include "test_framework.h"

#include "core/auth_store.h"
#include "core/config.h"
#include "core/paths.h"
#include "data/database.h"
#include "game/chart.h"
#include "net/api_client.h"
#include "net/http_client.h"
#include "utils/file_io.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

using sakura::core::AuthSessionData;
using sakura::core::AuthStore;
using sakura::core::Config;
using sakura::core::Paths;
using sakura::core::SavedAccountEntry;
using sakura::data::Database;
using sakura::game::GameResult;
using sakura::game::Grade;
using sakura::net::APIClient;
using sakura::net::AuthResult;
using sakura::net::AuthState;
using sakura::net::BootstrapSessionResult;
using sakura::net::HttpRequest;
using sakura::net::HttpResponse;
using sakura::net::MockHttpTransport;
using sakura::tests::Matchers::WithinAbs;

namespace
{

long long NowUnixSeconds()
{
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

class ScopedEnvVar
{
public:
    ScopedEnvVar(const char* name, const char* value)
        : m_name(name)
    {
#ifdef _WIN32
        char*       existing = nullptr;
        std::size_t len      = 0;
        if (_dupenv_s(&existing, &len, name) == 0 && existing != nullptr)
        {
            m_hadPrevious   = true;
            m_previousValue = existing;
        }
        if (existing != nullptr)
        {
            std::free(existing);
        }
        (void)_putenv_s(name, value != nullptr ? value : "");
#else
        if (const char* existing = std::getenv(name); existing != nullptr)
        {
            m_hadPrevious   = true;
            m_previousValue = existing;
        }
        if (value != nullptr && *value != '\0')
        {
            (void)setenv(name, value, 1);
        }
        else
        {
            (void)unsetenv(name);
        }
#endif
    }

    ~ScopedEnvVar()
    {
#ifdef _WIN32
        (void)_putenv_s(m_name.c_str(), m_hadPrevious ? m_previousValue.c_str() : "");
#else
        if (m_hadPrevious)
        {
            (void)setenv(m_name.c_str(), m_previousValue.c_str(), 1);
        }
        else
        {
            (void)unsetenv(m_name.c_str());
        }
#endif
    }

    ScopedEnvVar(const ScopedEnvVar&)            = delete;
    ScopedEnvVar& operator=(const ScopedEnvVar&) = delete;

private:
    std::string m_name;
    bool        m_hadPrevious = false;
    std::string m_previousValue;
};

struct ScopedV310TempEnv
{
    ScopedEnvVar clearRoamingEnv{ "SAKURA_ROAMING_AUTH_PATH", nullptr };
    fs::path     dir;
    fs::path     previousUserRoot;

    ScopedV310TempEnv()
    {
        static std::atomic<unsigned long long> seq{ 0ULL };
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto idx   = ++seq;
        dir = fs::path(SAKURA_SOURCE_DIR) / "build" / "qa" /
              ("test_v310_" + std::to_string(stamp) + "_" + std::to_string(idx));
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir / "config", ec);
        fs::create_directories(dir / "data", ec);

        previousUserRoot = fs::path(Paths::User());
        Paths::SetUserRoot(dir);
        Config::GetInstance().Load((dir / "config" / "settings.json").string());
        Database::GetInstance().Shutdown();
        (void)Database::GetInstance().Initialize((dir / "data" / "sakura.db").string());
    }

    ~ScopedV310TempEnv()
    {
        Database::GetInstance().Shutdown();
        Paths::SetUserRoot(previousUserRoot);
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
};

std::string ReadWholeFile(const fs::path& filePath)
{
    std::ifstream ifs(filePath, std::ios::binary);
    if (!ifs)
        return {};
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

std::string ExtractBearerToken(const HttpRequest& req)
{
    for (const auto& [k, v] : req.headers)
    {
        if ((k == "Authorization" || k == "authorization") && v.starts_with("Bearer "))
            return v.substr(7);
    }
    return {};
}

std::string ExtractPathFromUrl(std::string_view url)
{
    const auto schemePos = url.find("://");
    if (schemePos == std::string_view::npos)
        return std::string(url);
    const auto slashPos = url.find('/', schemePos + 3u);
    return (slashPos == std::string_view::npos) ? std::string("/") : std::string(url.substr(slashPos));
}

AuthSessionData MakeFormalSession(std::string userId,
                                  std::string username,
                                  std::string accessToken,
                                  std::string refreshToken,
                                  long long   expiresAt,
                                  long long   lastUsedAt,
                                  double      totalPP          = 2400.0,
                                  double      sakuraRating     = 15.20,
                                  std::string danBadge         = "十段",
                                  bool        rememberPassword = false,
                                  std::string password         = {})
{
    AuthSessionData sess;
    sess.serverUrl                = "https://vault-v310.sakura.test";
    sess.activeUserId             = userId;
    sess.accessToken              = std::move(accessToken);
    sess.refreshToken             = std::move(refreshToken);
    sess.rememberPassword         = rememberPassword;
    sess.password                 = std::move(password);
    sess.expiresAt                = expiresAt;
    sess.profile.userId           = std::move(userId);
    sess.profile.username         = std::move(username);
    sess.profile.isGuest          = false;
    sess.profile.totalPP          = totalPP;
    sess.profile.sakuraRating     = sakuraRating;
    sess.profile.danBadge         = std::move(danBadge);
    sess.profile.serverUrl        = sess.serverUrl;
    sess.profile.rememberPassword = rememberPassword;
    sess.profile.expiresAt        = expiresAt;
    sess.profile.lastUsedAt       = lastUsedAt;
    return sess;
}

} // namespace

TEST_CASE("AuthStore default isolation guarantees zero real APPDATA access for default and custom store paths", "[auth][v310]")
{
    ScopedV310TempEnv env;

    AuthStore defaultStore;
    REQUIRE(!defaultStore.IsRoamingSyncEnabled());
    REQUIRE(defaultStore.ResolveRoamingStorePath().empty());

    const fs::path customPrimary = env.dir / "config" / "isolated_primary.json";
    AuthStore customStore(customPrimary);
    REQUIRE(!customStore.IsRoamingSyncEnabled());
    REQUIRE(customStore.ResolveRoamingStorePath().empty());

    const long long nowSec = NowUnixSeconds();
    customStore.UpsertActiveSession(
        MakeFormalSession("u_iso_310", "IsoTester", "jwt_iso", "rt_iso", nowSec + 3600, nowSec));
    REQUIRE(customStore.Save());
    REQUIRE(fs::is_regular_file(customPrimary));
    REQUIRE(customStore.ResolveRoamingStorePath().empty());

    AuthStore reassignedStore;
    reassignedStore.SetCustomStorePath(env.dir / "config" / "reassigned_primary.json");
    REQUIRE(!reassignedStore.IsRoamingSyncEnabled());
    REQUIRE(reassignedStore.ResolveRoamingStorePath().empty());

    APIClient isolatedClient(nullptr,
                             (env.dir / "data" / "iso_queue.json").string(),
                             (env.dir / "config" / "iso_client_auth.json").string());
    REQUIRE(!isolatedClient.GetAuthStore().IsRoamingSyncEnabled());
    REQUIRE(isolatedClient.GetAuthStore().ResolveRoamingStorePath().empty());
    isolatedClient.Shutdown();

    for (const char* disabledVal : { "0", "false", "OFF" })
    {
        ScopedEnvVar disableEnv("SAKURA_ROAMING_AUTH_PATH", disabledVal);
        AuthStore    roamingCandidate;
        roamingCandidate.SetRoamingSyncEnabled(true);
        REQUIRE(roamingCandidate.ResolveRoamingStorePath().empty());
    }

    const fs::path envVaultPath = env.dir / "sandbox_roaming" / "auth_session.json";
    {
        ScopedEnvVar redirectEnv("SAKURA_ROAMING_AUTH_PATH", envVaultPath.string().c_str());
        AuthStore    redirectedDefaultStore;
        redirectedDefaultStore.SetRoamingSyncEnabled(true);
        REQUIRE(redirectedDefaultStore.ResolveRoamingStorePath() == envVaultPath);

        customStore.SetRoamingSyncEnabled(true);
        REQUIRE(customStore.ResolveRoamingStorePath().empty());
    }
}

TEST_CASE("AuthStore fresh portable folder auto-imports roaming vault, merges 5-slot MRU timestamps, and dual-writes atomically", "[auth][v310]")
{
    ScopedV310TempEnv env;

    const fs::path roamingVaultPath = env.dir / "roaming_appdata" / "Sakura" / "config" / "auth_session.json";
    const fs::path desktopAuthPath  = env.dir / "desktop_install" / "config" / "auth_session.json";
    const fs::path freshPortable    = env.dir / "portable_unzip_v310" / "userdata" / "config" / "auth_session.json";
    const long long baseTs          = NowUnixSeconds();

    {
        AuthStore desktopStore(desktopAuthPath);
        desktopStore.SetCustomRoamingStorePath(roamingVaultPath);
        desktopStore.SetRoamingSyncEnabled(true);
        desktopStore.UpsertActiveSession(
            MakeFormalSession("uid_slot_1", "SlotOne", "jwt_s1", "rt_s1", baseTs + 86400, baseTs + 10, 1200.0, 12.5, "六段"));
        desktopStore.UpsertActiveSession(
            MakeFormalSession("uid_slot_2", "SlotTwo", "jwt_s2", "rt_s2", baseTs + 86400, baseTs + 20, 2650.0, 15.8, "皆传",
                              true, "PortableBridgePwd!310"));
        REQUIRE(desktopStore.Save());
    }

    REQUIRE(fs::is_regular_file(desktopAuthPath));
    REQUIRE(fs::is_regular_file(roamingVaultPath));
    REQUIRE(!fs::exists(freshPortable));

    {
        AuthStore portableStore(freshPortable);
        portableStore.SetCustomRoamingStorePath(roamingVaultPath);
        portableStore.SetRoamingSyncEnabled(true);

        REQUIRE(portableStore.Load());
        REQUIRE(fs::is_regular_file(freshPortable));
        REQUIRE(portableStore.HasActiveSession());

        const AuthSessionData imported = portableStore.GetSession();
        REQUIRE(imported.activeUserId == "uid_slot_2");
        REQUIRE(imported.profile.username == "SlotTwo");
        REQUIRE(imported.accessToken == "jwt_s2");
        REQUIRE(imported.refreshToken == "rt_s2");
        REQUIRE(imported.rememberPassword);
        REQUIRE(imported.password == "PortableBridgePwd!310");
        REQUIRE(portableStore.GetSavedAccounts().size() == 2);

        portableStore.UpdateProfileMetadata(3100.5, 16.42, "皆传", "SlotTwoRenamed");
        REQUIRE(portableStore.Save());

        AuthStore verifyVault(roamingVaultPath);
        REQUIRE(verifyVault.Load());
        REQUIRE(verifyVault.GetSession().profile.username == "SlotTwoRenamed");
        REQUIRE_THAT(verifyVault.GetSession().profile.totalPP, WithinAbs(3100.5, 1e-4));
        REQUIRE_THAT(verifyVault.GetSession().profile.sakuraRating, WithinAbs(16.42, 1e-4));
    }

    const fs::path mergePrimaryPath = env.dir / "merge_case" / "primary_auth.json";
    const fs::path mergeRoamingPath = env.dir / "merge_case" / "roaming_auth.json";

    {
        AuthStore seedPrimary(mergePrimaryPath);
        seedPrimary.SetRoamingSyncEnabled(false);
        seedPrimary.UpsertActiveSession(
            MakeFormalSession("uid_m1", "Merge1_Oldest", "jwt_m1", "rt_m1", baseTs + 86400, baseTs + 100, 1000.0, 10.0, "初段"));
        seedPrimary.UpsertActiveSession(
            MakeFormalSession("uid_m2", "Merge2_StaleLocal", "jwt_m2_old", "rt_m2_old", baseTs + 86400, baseTs + 200, 1500.0, 12.0, "五段"));
        seedPrimary.UpsertActiveSession(
            MakeFormalSession("uid_m3", "Merge3", "jwt_m3", "rt_m3", baseTs + 86400, baseTs + 300, 1800.0, 13.0, "七段"));
        seedPrimary.UpsertActiveSession(
            MakeFormalSession("uid_m4", "Merge4", "jwt_m4", "rt_m4", baseTs + 86400, baseTs + 400, 2100.0, 14.0, "八段"));
        REQUIRE(seedPrimary.Save());
    }

    {
        AuthStore seedRoaming(mergeRoamingPath);
        seedRoaming.SetRoamingSyncEnabled(false);
        seedRoaming.UpsertActiveSession(
            MakeFormalSession("uid_m5", "Merge5", "jwt_m5", "rt_m5", baseTs + 86400, baseTs + 500, 2400.0, 15.0, "九段"));
        seedRoaming.UpsertActiveSession(
            MakeFormalSession("uid_m2", "Merge2_FreshRoaming", "jwt_m2_new", "rt_m2_new", baseTs + 86400, baseTs + 600, 2950.0, 16.1, "十段"));
        seedRoaming.UpsertActiveSession(
            MakeFormalSession("uid_m6", "Merge6_NewestActive", "jwt_m6", "rt_m6", baseTs + 86400, baseTs + 700, 3400.0, 16.9, "皆传"));
        REQUIRE(seedRoaming.Save());
    }

    {
        AuthStore mergedStore(mergePrimaryPath);
        mergedStore.SetCustomRoamingStorePath(mergeRoamingPath);
        mergedStore.SetRoamingSyncEnabled(true);
        REQUIRE(mergedStore.Load());

        const AuthSessionData mergedSess = mergedStore.GetSession();
        REQUIRE(mergedSess.activeUserId == "uid_m6");
        REQUIRE(mergedSess.accessToken == "jwt_m6");

        const auto slots = mergedStore.GetSavedAccounts();
        REQUIRE(slots.size() == AuthStore::MAX_SAVED_ACCOUNTS);
        REQUIRE(slots.size() == 5);
        REQUIRE(slots[0].userId == "uid_m6");
        REQUIRE(slots[1].userId == "uid_m2");
        REQUIRE(slots[1].username == "Merge2_FreshRoaming");
        REQUIRE_THAT(slots[1].totalPP, WithinAbs(2950.0, 1e-4));
        REQUIRE(slots[2].userId == "uid_m5");
        REQUIRE(slots[3].userId == "uid_m4");
        REQUIRE(slots[4].userId == "uid_m3");
        REQUIRE(std::none_of(slots.begin(), slots.end(),
                             [](const SavedAccountEntry& e) { return e.userId == "uid_m1"; }));

        AuthStore reloadedRoaming(mergeRoamingPath);
        REQUIRE(reloadedRoaming.Load());
        REQUIRE(reloadedRoaming.GetSavedAccounts().size() == 5);
        REQUIRE(reloadedRoaming.GetSession().activeUserId == "uid_m6");
    }
}

TEST_CASE("rememberPassword encrypts secret on disk, wipes on opt-out or guest, and updates on UpgradeGuest and ChangePassword", "[auth][v310]")
{
    ScopedV310TempEnv env;

    const fs::path primaryPath = env.dir / "pwd_test" / "primary_auth.json";
    const fs::path roamingPath = env.dir / "pwd_test" / "roaming_auth.json";
    const long long nowSec     = NowUnixSeconds();

    {
        AuthStore guestStore(primaryPath);
        guestStore.SetCustomRoamingStorePath(roamingPath);
        guestStore.SetRoamingSyncEnabled(true);

        AuthSessionData guestSess;
        guestSess.serverUrl                = "https://pwd.sakura.test";
        guestSess.activeUserId             = "u_guest_310";
        guestSess.accessToken              = "jwt_guest_310";
        guestSess.refreshToken             = "rt_guest_310";
        guestSess.rememberPassword         = true;
        guestSess.password                 = "GuestForbiddenSecretPwd!";
        guestSess.expiresAt                = nowSec + 86400;
        guestSess.profile.userId           = "u_guest_310";
        guestSess.profile.username         = "GuestBlossom";
        guestSess.profile.isGuest          = true;
        guestSess.profile.rememberPassword = true;
        guestStore.UpsertActiveSession(guestSess);
        guestStore.SetRememberPassword(true, "GuestForbiddenSecretPwd!");
        REQUIRE(guestStore.Save());
        REQUIRE(guestStore.GetSession().password.empty());

        const std::string rawPrimary = ReadWholeFile(primaryPath);
        REQUIRE(rawPrimary.find("GuestForbiddenSecretPwd!") == std::string::npos);
        const auto parsedGuest = nlohmann::json::parse(rawPrimary);
        REQUIRE(parsedGuest.value("encrypted_password", std::string("")).empty());
        for (const auto& slot : parsedGuest.value("saved_accounts", nlohmann::json::array()))
        {
            REQUIRE(slot.value("encrypted_password", std::string("")).empty());
        }
    }

    const std::string guestId       = "u_upgradable_310";
    const std::string upgradedName  = "FormalSakura310";
    const std::string initialPwd    = "Initial#SakuraPwd_310!";
    const std::string rotatedPwd    = "Rotated#SakuraPwd_999!";
    const long long   futureExpires = nowSec + 7LL * 86400LL;

    auto mock = std::make_shared<MockHttpTransport>([=](const HttpRequest& req) {
        HttpResponse res;
        if (req.url.ends_with("/api/v1/auth/guest"))
        {
            res.statusCode = 200;
            res.body = nlohmann::json({
                { "ok", true },
                { "token", "jwt_guest_init" },
                { "refresh_token", "rt_guest_init" },
                { "expires_at", futureExpires },
                { "user", { { "id", guestId }, { "username", "Guest_310" }, { "is_guest", true }, { "total_pp", 0.0 }, { "sakura_rating", 0.0 }, { "dan_badge", "" } } }
            }).dump();
            return res;
        }
        if (req.url.ends_with("/api/v1/auth/upgrade-guest"))
        {
            res.statusCode = 200;
            res.body = nlohmann::json({
                { "ok", true },
                { "token", "jwt_upgraded_310" },
                { "refresh_token", "rt_upgraded_310" },
                { "expires_at", futureExpires },
                { "user", { { "id", guestId }, { "username", upgradedName }, { "is_guest", false }, { "total_pp", 1500.0 }, { "sakura_rating", 13.5 }, { "dan_badge", "七段" } } }
            }).dump();
            return res;
        }
        if (req.url.ends_with("/api/v1/auth/change-password"))
        {
            const auto body = nlohmann::json::parse(req.body, nullptr, false);
            if (body.value("old_password", "") == initialPwd && body.value("new_password", "") == rotatedPwd)
            {
                res.statusCode = 200;
                res.body = nlohmann::json({
                    { "ok", true },
                    { "token", "jwt_after_pwd_change" },
                    { "refresh_token", "rt_after_pwd_change" },
                    { "expires_at", futureExpires },
                    { "user", { { "id", guestId }, { "username", upgradedName }, { "is_guest", false }, { "total_pp", 1500.0 }, { "sakura_rating", 13.5 }, { "dan_badge", "七段" } } }
                }).dump();
                return res;
            }
            res.statusCode = 401;
            res.body       = R"({"ok":false,"code":"invalid_password","error":"Wrong password"})";
            return res;
        }
        res.statusCode = 404;
        return res;
    });

    const fs::path clientQueue   = env.dir / "pwd_test" / "client_queue.json";
    const fs::path clientPrimary = env.dir / "pwd_test" / "client_primary.json";
    const fs::path clientRoaming = env.dir / "pwd_test" / "client_roaming.json";

    APIClient client(mock, clientQueue.string(), clientPrimary.string());
    client.GetAuthStore().SetCustomRoamingStorePath(clientRoaming);
    client.GetAuthStore().SetRoamingSyncEnabled(true);
    client.SetServerUrl("https://pwd.sakura.test");

    REQUIRE(client.LoginGuest("Guest_310").ok);
    client.SetRememberPassword(true);

    const AuthResult upgRes = client.UpgradeGuest(upgradedName, initialPwd);
    REQUIRE(upgRes.ok);
    REQUIRE(!client.GetCurrentUser().isGuest);
    REQUIRE(client.GetRememberPassword());
    REQUIRE(client.GetAuthStore().GetSession().password == initialPwd);

    for (const fs::path& diskFile : { clientPrimary, clientRoaming })
    {
        const std::string raw = ReadWholeFile(diskFile);
        REQUIRE(!raw.empty());
        REQUIRE(raw.find(initialPwd) == std::string::npos);
        const auto j            = nlohmann::json::parse(raw);
        const std::string encPw = j.value("encrypted_password", "");
#ifdef _WIN32
        REQUIRE(encPw.starts_with("dpapi:"));
#else
        REQUIRE(encPw.starts_with("obf:"));
#endif
        const auto decPwd = AuthStore::UnprotectSecret(encPw);
        REQUIRE(decPwd.has_value());
        REQUIRE(*decPwd == initialPwd);
    }

    const AuthResult chgRes = client.ChangePassword(initialPwd, rotatedPwd);
    REQUIRE(chgRes.ok);
    REQUIRE(client.GetRememberPassword());
    REQUIRE(client.GetAuthStore().GetSession().password == rotatedPwd);

    for (const fs::path& diskFile : { clientPrimary, clientRoaming })
    {
        const std::string raw = ReadWholeFile(diskFile);
        REQUIRE(raw.find(initialPwd) == std::string::npos);
        REQUIRE(raw.find(rotatedPwd) == std::string::npos);
        const auto decNew = AuthStore::UnprotectSecret(nlohmann::json::parse(raw).value("encrypted_password", ""));
        REQUIRE(decNew.has_value());
        REQUIRE(*decNew == rotatedPwd);
    }

    {
        AuthStore reloaded(clientPrimary);
        REQUIRE(reloaded.Load());
        REQUIRE(reloaded.GetRememberPassword());
        REQUIRE(reloaded.GetSession().password == rotatedPwd);
    }

    client.SetRememberPassword(false);
    REQUIRE(!client.GetRememberPassword());
    REQUIRE(client.IsAuthenticated());
    REQUIRE(client.GetAuthStore().GetSession().password.empty());

    for (const fs::path& diskFile : { clientPrimary, clientRoaming })
    {
        const std::string raw = ReadWholeFile(diskFile);
        REQUIRE(raw.find(rotatedPwd) == std::string::npos);
        const auto j = nlohmann::json::parse(raw);
        REQUIRE(!j.value("remember_password", false));
        REQUIRE(j.value("encrypted_password", std::string{}).empty());
        for (const auto& slot : j.value("saved_accounts", nlohmann::json::array()))
        {
            REQUIRE(!slot.value("remember_password", false));
            REQUIRE(slot.value("encrypted_password", std::string{}).empty());
        }
    }

    client.Shutdown();
}

TEST_CASE("APIClient::LoadFromConfig enters AuthenticatedOffline when refreshToken or rememberPassword exists without accessToken", "[auth][v310]")
{
    ScopedV310TempEnv env;
    const long long nowSec = NowUnixSeconds();

    {
        const fs::path authPath  = env.dir / "cold_a" / "auth.json";
        const fs::path queuePath = env.dir / "cold_a" / "queue.json";
        {
            AuthStore seed(authPath);
            seed.UpsertActiveSession(
                MakeFormalSession("u_cold_rt", "RefreshOnlyHero", "", "rt_recoverable_310", 1, nowSec));
            REQUIRE(seed.Save());
        }
        APIClient client(nullptr, queuePath.string(), authPath.string());
        client.LoadFromConfig();
        REQUIRE(client.GetAuthState() == AuthState::AuthenticatedOffline);
        REQUIRE(client.IsAuthenticated());
        REQUIRE(client.GetCurrentUser().username == "RefreshOnlyHero");
        client.Shutdown();
    }

    {
        const fs::path authPath  = env.dir / "cold_b" / "auth.json";
        const fs::path queuePath = env.dir / "cold_b" / "queue.json";
        {
            AuthStore seed(authPath);
            seed.UpsertActiveSession(
                MakeFormalSession("u_cold_pwd", "RememberOnlyHero", "", "", 1, nowSec,
                                  2800.0, 15.9, "皆传", true, "ColdStartAutoRelogin#310"));
            REQUIRE(seed.Save());
        }
        APIClient client(nullptr, queuePath.string(), authPath.string());
        client.LoadFromConfig();
        REQUIRE(client.GetAuthState() == AuthState::AuthenticatedOffline);
        REQUIRE(client.IsAuthenticated());
        REQUIRE(client.GetRememberPassword());
        REQUIRE(client.GetCurrentUser().username == "RememberOnlyHero");
        client.Shutdown();
    }

    {
        const fs::path authPath  = env.dir / "cold_c" / "auth.json";
        const fs::path queuePath = env.dir / "cold_c" / "queue.json";
        {
            AuthStore seed(authPath);
            seed.UpsertActiveSession(
                MakeFormalSession("u_cold_exp", "TrulyExpiredUser", "", "", 1, nowSec));
            seed.ClearActiveTokensKeepIdentity();
            REQUIRE(seed.Save());
        }
        APIClient client(nullptr, queuePath.string(), authPath.string());
        client.LoadFromConfig();
        REQUIRE(client.GetAuthState() == AuthState::SessionExpired);
        REQUIRE(!client.IsAuthenticated());
        REQUIRE(client.GetCurrentUser().username == "TrulyExpiredUser");
        client.Shutdown();
    }
}

TEST_CASE("BootstrapSession enforces strict serial order, silent login fallback on refresh 401, and credential preservation on outage/502", "[auth][v310]")
{
    ScopedV310TempEnv env;

    const long long nowSec       = NowUnixSeconds();
    const long long futureExpiry = nowSec + 7LL * 86400LL;
    Config::GetInstance().Set("online.settings_updated_at", nowSec);
    REQUIRE(Config::GetInstance().SaveForce());

    std::mutex               traceMutex;
    std::vector<std::string> callTrace;
    std::atomic<int>         simulatedFault{ 0 };
    std::atomic<bool>        rejectRefresh401{ false };

    const std::string savedPwd     = "ResilientSakura#310";
    const std::string freshJwt     = "jwt_bootstrapped_fresh_310";
    const std::string freshRefresh = "rt_bootstrapped_fresh_310";

    auto mock = std::make_shared<MockHttpTransport>([&](const HttpRequest& req) {
        {
            std::lock_guard<std::mutex> lk(traceMutex);
            callTrace.push_back(req.method + " " + ExtractPathFromUrl(req.url));
        }

        HttpResponse res;
        const int fault = simulatedFault.load();
        if (fault < 0)
        {
            res.statusCode = 0;
            res.error      = "Simulated network outage";
            return res;
        }
        if (fault >= 500)
        {
            res.statusCode = fault;
            res.body       = R"({"ok":false,"error":"Bad Gateway"})";
            return res;
        }

        const nlohmann::json userObj = {
            { "id", "u_boot_310" },
            { "username", "BootstrapHero" },
            { "is_guest", false },
            { "total_pp", 3520.0 },
            { "sakura_rating", 16.75 },
            { "dan_badge", "皆传" }
        };

        if (req.url.ends_with("/api/v1/auth/refresh"))
        {
            if (rejectRefresh401.load())
            {
                res.statusCode = 401;
                res.body       = R"({"ok":false,"code":"session_expired","error":"Refresh token expired"})";
                return res;
            }
            res.statusCode = 200;
            res.body = nlohmann::json({
                { "ok", true },
                { "token", freshJwt },
                { "refresh_token", freshRefresh },
                { "expires_at", futureExpiry },
                { "user", userObj }
            }).dump();
            return res;
        }

        if (req.url.ends_with("/api/v1/auth/login"))
        {
            const auto body = nlohmann::json::parse(req.body, nullptr, false);
            if (body.value("username", "") == "BootstrapHero" && body.value("password", "") == savedPwd)
            {
                res.statusCode = 200;
                res.body = nlohmann::json({
                    { "ok", true },
                    { "token", freshJwt },
                    { "refresh_token", freshRefresh },
                    { "expires_at", futureExpiry },
                    { "user", userObj }
                }).dump();
                return res;
            }
            res.statusCode = 401;
            res.body       = R"({"ok":false,"code":"invalid_credentials","error":"Invalid password"})";
            return res;
        }

        if (ExtractBearerToken(req) != freshJwt)
        {
            res.statusCode = 401;
            res.body       = R"({"ok":false,"error":"Expected freshly renewed JWT"})";
            return res;
        }

        if (req.url.ends_with("/api/v1/auth/me"))
        {
            res.statusCode = 200;
            res.body       = nlohmann::json({ { "ok", true }, { "user", userObj } }).dump();
            return res;
        }

        if (req.url.ends_with("/api/v1/scores"))
        {
            res.statusCode = 200;
            res.body = nlohmann::json({
                { "ok", true }, { "score_id", "sc_flushed_310" }, { "rank", 1 },
                { "pp", 310.0 }, { "total_pp", 3520.0 }, { "new_best", true }
            }).dump();
            return res;
        }

        if (req.url.ends_with("/api/v1/sync/push"))
        {
            res.statusCode = 200;
            res.body = nlohmann::json({
                { "ok", true },
                { "scores_merged", 1 },
                { "synced_at", nowSec },
                { "scores", nlohmann::json::array({
                    {
                        { "chart_id", "sakura_breath" }, { "chart_title", "Sakura Breath" },
                        { "chart_hash", "hash_310" }, { "difficulty", "Master" }, { "difficulty_level", 12.5 },
                        { "score", 997500 }, { "accuracy", 99.75 }, { "max_combo", 640 }, { "grade", "SS" },
                        { "perfect_count", 638 }, { "great_count", 2 }, { "good_count", 0 },
                        { "bad_count", 0 }, { "miss_count", 0 }, { "is_full_combo", true },
                        { "is_all_perfect", false }, { "played_at", nowSec }
                    }
                }) },
                { "achievements", nlohmann::json::array() },
                { "course_records", nlohmann::json::array() },
                { "settings", nlohmann::json::object() },
                { "settings_updated_at", nowSec }
            }).dump();
            return res;
        }

        res.statusCode = 404;
        return res;
    });

    GameResult queuedPlay{};
    queuedPlay.chartId         = "sakura_awakening";
    queuedPlay.chartTitle      = "Sakura Awakening";
    queuedPlay.chartHash       = "hash_awakening_310";
    queuedPlay.difficulty      = "Expert";
    queuedPlay.difficultyLevel = 10.5f;
    queuedPlay.score           = 991000;
    queuedPlay.accuracy        = 99.1f;
    queuedPlay.maxCombo        = 400;
    queuedPlay.grade           = Grade::SS;
    queuedPlay.perfectCount    = 396;
    queuedPlay.greatCount      = 4;
    queuedPlay.totalJudgments  = 400;
    queuedPlay.isFullCombo     = true;
    queuedPlay.assisted        = false;
    queuedPlay.playbackRate    = 1.0f;
    queuedPlay.playedAt        = nowSec;

    {
        const fs::path authPath  = env.dir / "boot_serial" / "auth.json";
        const fs::path queuePath = env.dir / "boot_serial" / "queue.json";
        {
            AuthStore seed(authPath);
            seed.UpsertActiveSession(
                MakeFormalSession("u_boot_310", "BootstrapHero", "", "rt_initial_310", 1, nowSec,
                                  3200.0, 16.2, "皆传", true, savedPwd));
            REQUIRE(seed.Save());
        }

        APIClient client(mock, queuePath.string(), authPath.string());
        client.LoadFromConfig();
        client.SetServerUrl("https://boot.sakura.test");

        simulatedFault.store(-1);
        REQUIRE(client.SubmitScore(queuedPlay).queuedOffline);
        REQUIRE(client.GetPendingScoreCount() == 1);

        simulatedFault.store(0);
        {
            std::lock_guard<std::mutex> lk(traceMutex);
            callTrace.clear();
        }

        const BootstrapSessionResult bootRes = client.BootstrapSession(true);
        REQUIRE(bootRes.ok);
        REQUIRE(!bootRes.reloggedIn);
        REQUIRE(bootRes.authState == AuthState::AuthenticatedOnline);
        REQUIRE(bootRes.flushedCount == 1);
        REQUIRE(bootRes.cloudSync.ok);
        REQUIRE(bootRes.cloudSync.scoresPulled == 1);
        REQUIRE(client.GetPendingScoreCount() == 0);

        std::vector<std::string> snapshot;
        {
            std::lock_guard<std::mutex> lk(traceMutex);
            snapshot = callTrace;
        }
        REQUIRE(snapshot.size() == 4);
        REQUIRE(snapshot[0] == "POST /api/v1/auth/refresh");
        REQUIRE(snapshot[1] == "GET /api/v1/auth/me");
        REQUIRE(snapshot[2] == "POST /api/v1/scores");
        REQUIRE(snapshot[3] == "POST /api/v1/sync/push");

        client.Shutdown();
    }

    {
        const fs::path authPath  = env.dir / "boot_resilience" / "auth.json";
        const fs::path queuePath = env.dir / "boot_resilience" / "queue.json";
        {
            AuthStore seed(authPath);
            seed.UpsertActiveSession(
                MakeFormalSession("u_boot_310", "BootstrapHero", "", "rt_revoked_310", 1, nowSec,
                                  3200.0, 16.2, "皆传", true, savedPwd));
            REQUIRE(seed.Save());
        }

        APIClient client(mock, queuePath.string(), authPath.string());
        client.LoadFromConfig();
        client.SetServerUrl("https://boot.sakura.test");

        for (int faultCode : { -1, 502 })
        {
            simulatedFault.store(faultCode);
            const BootstrapSessionResult faultRes = client.BootstrapSession(true);
            REQUIRE(!faultRes.ok);
            REQUIRE(faultRes.authState == AuthState::AuthenticatedOffline);
            REQUIRE(client.IsAuthenticated());
            REQUIRE(client.GetRefreshToken() == "rt_revoked_310");
            REQUIRE(client.GetRememberPassword());
            REQUIRE(client.GetAuthStore().GetSession().password == savedPwd);
        }

        simulatedFault.store(0);
        rejectRefresh401.store(true);
        {
            std::lock_guard<std::mutex> lk(traceMutex);
            callTrace.clear();
        }

        std::atomic<bool>      asyncDone{ false };
        BootstrapSessionResult asyncRes{};
        client.BootstrapSessionAsync(false, [&](BootstrapSessionResult r) {
            asyncRes = std::move(r);
            asyncDone.store(true);
        });
        for (int i = 0; i < 200 && !asyncDone.load(); ++i)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            client.PumpCallbacks();
        }
        REQUIRE(asyncDone.load());
        REQUIRE(asyncRes.ok);
        REQUIRE(asyncRes.reloggedIn);
        REQUIRE(asyncRes.authState == AuthState::AuthenticatedOnline);
        REQUIRE(client.GetAuthState() == AuthState::AuthenticatedOnline);
        REQUIRE(client.GetAuthToken() == freshJwt);
        REQUIRE(client.GetRefreshToken() == freshRefresh);
        REQUIRE(client.GetRememberPassword());
        REQUIRE(client.GetAuthStore().GetSession().password == savedPwd);

        std::vector<std::string> snapshot;
        {
            std::lock_guard<std::mutex> lk(traceMutex);
            snapshot = callTrace;
        }
        REQUIRE(snapshot.size() == 3);
        REQUIRE(snapshot[0] == "POST /api/v1/auth/refresh");
        REQUIRE(snapshot[1] == "POST /api/v1/auth/login");
        REQUIRE(snapshot[2] == "GET /api/v1/auth/me");

        client.Shutdown();
    }
}
