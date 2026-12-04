// account_drawer.cpp — 全场景滑出式在线账号与云同步抽屉实现 (v2.3.0)

#include "ui/account_drawer.h"

#include "audio/audio_manager.h"
#include "core/input.h"
#include "game/pp_calculator.h"
#include "ui/toast.h"
#include "ui/ui_icon.h"
#include "ui/visual_style.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace sakura::ui
{

namespace
{
constexpr float kDrawerWidth = 0.345f;
constexpr float kDrawerTopY  = 0.042f;
constexpr sakura::core::Color kGold { 250, 216, 157, 255 };
constexpr sakura::core::Color kPink { 246, 178, 206, 255 };
constexpr sakura::core::Color kMint { 152, 236, 194, 255 };
constexpr sakura::core::Color kCoral{ 255, 134, 150, 255 };
constexpr sakura::core::Color kDim  { 168, 178, 204, 255 };
constexpr sakura::core::Color kWhite{ 248, 242, 248, 255 };

bool PointInRect(sakura::core::NormRect r, float x, float y)
{
    return x >= r.x && x <= r.x + r.width && y >= r.y && y <= r.y + r.height;
}

std::unique_ptr<Button> MakeDrawerBtn(sakura::core::NormRect rect,
                                      const std::string& label,
                                      sakura::core::FontHandle font,
                                      ButtonVariant variant,
                                      std::function<void()> onClick,
                                      float fontSize = 0.0175f)
{
    auto b = std::make_unique<Button>(rect, label, font, fontSize, 0.009f);
    b->SetTextAlign(sakura::core::TextAlign::Center);
    VisualStyle::ApplyButton(b.get(), variant);
    b->SetOnClick(std::move(onClick));
    return b;
}
} // namespace

AccountDrawer::AccountDrawer(sakura::core::FontHandle font)
    : m_font(font)
{
}

AccountDrawer::~AccountDrawer()
{
    *m_alive = false;
    Close();
}

sakura::core::NormRect AccountDrawer::DrawerRect() const
{
    const float t = std::clamp(m_animProgress, 0.0f, 1.0f);
    const float eased = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
    const float x = 1.0f - kDrawerWidth * eased;
    return { x, kDrawerTopY, kDrawerWidth, 1.0f - kDrawerTopY };
}

sakura::core::NormRect AccountDrawer::SavedSlotRect(int slot) const
{
    const auto dr = DrawerRect();
    return { dr.x + 0.018f, 0.730f + static_cast<float>(slot) * 0.044f, dr.width - 0.036f, 0.038f };
}

sakura::core::NormRect AccountDrawer::SavedRemoveRect(int slot) const
{
    const auto sr = SavedSlotRect(slot);
    return { sr.x + sr.width - 0.030f, sr.y + 0.005f, 0.024f, 0.028f };
}

void AccountDrawer::RefreshSavedSlots()
{
    m_savedAccounts = sakura::net::APIClient::GetInstance().GetSavedAccounts();
    if (m_savedAccounts.size() > 5)
        m_savedAccounts.resize(5);
}

void AccountDrawer::SyncRememberToggleFromSession()
{
    if (!m_toggleRememberLogin)
        return;
    const auto& api = sakura::net::APIClient::GetInstance();
    const auto st   = api.GetAuthState();
    const auto user = api.GetCurrentUser();
    const bool activeRegistered =
        (st == sakura::net::AuthState::AuthenticatedOnline ||
         st == sakura::net::AuthState::AuthenticatedOffline) &&
        !user.isGuest;
    m_toggleRememberLogin->SetOn(activeRegistered ? api.GetRememberPassword() : true, false);
}

void AccountDrawer::OnRememberToggleChanged(bool on)
{
    auto& api = sakura::net::APIClient::GetInstance();
    const auto st   = api.GetAuthState();
    const auto user = api.GetCurrentUser();
    const bool activeRegistered =
        (st == sakura::net::AuthState::AuthenticatedOnline ||
         st == sakura::net::AuthState::AuthenticatedOffline) &&
        !user.isGuest;

    api.SetRememberPassword(on, m_inputPassword ? m_inputPassword->GetText() : "");
    if (activeRegistered)
    {
        if (!on)
            m_statusMessage = "已关闭自动重登并擦除保存的加密密码（当前在线令牌仍有效）";
        RefreshSavedSlots();
    }
}

void AccountDrawer::EnsureControls()
{
    if (m_inputUsername)
        return;
    if (m_font == 0)
        m_font = sakura::core::ResourceManager::GetInstance().GetDefaultFontHandle();

    auto& api = sakura::net::APIClient::GetInstance();
    m_inputServer      = std::make_unique<TextInput>(sakura::core::NormRect{ 0.673f, 0.215f, 0.309f, 0.036f }, m_font, 0.0165f, 128);
    m_inputUsername    = std::make_unique<TextInput>(sakura::core::NormRect{ 0.673f, 0.273f, 0.309f, 0.036f }, m_font, 0.0170f, 32);
    m_inputPassword    = std::make_unique<TextInput>(sakura::core::NormRect{ 0.673f, 0.331f, 0.309f, 0.036f }, m_font, 0.0170f, 64);
    m_inputNewPassword = std::make_unique<TextInput>(sakura::core::NormRect{ 0.673f, 0.389f, 0.309f, 0.036f }, m_font, 0.0170f, 64);

    m_inputServer->SetText(api.GetServerUrl());
    m_inputServer->SetPlaceholder("在线服地址 (默认 https://steven-lee.tech:233)");
    m_inputUsername->SetPlaceholder("用户名 / 昵称 (2~24 字符)");
    m_inputPassword->SetPlaceholder("登录密码 (至少 6 位，访客免填)");
    m_inputPassword->SetPasswordMode(true);
    m_inputNewPassword->SetPlaceholder("新密码 (至少 6 位)");
    m_inputNewPassword->SetPasswordMode(true);
    m_inputNewPassword->SetVisible(false);

    m_toggleRememberLogin = std::make_unique<sakura::ui::Toggle>(
        sakura::core::NormRect{ 0.938f, 0.375f, 0.044f, 0.032f }, true, m_font, 0.0136f);
    m_toggleRememberLogin->SetOnChange([this](bool on)
    {
        OnRememberToggleChanged(on);
    });

    auto onAuthDone = [this](const sakura::net::AuthResult& r)
    {
        m_busy = false;
        RefreshSavedSlots();
        if (r.ok)
        {
            m_changePwdMode = false;
            if (m_inputUsername)    m_inputUsername->SetText(r.user.username);
            if (m_inputPassword)    m_inputPassword->SetText("");
            if (m_inputNewPassword) m_inputNewPassword->SetText("");
            SyncRememberToggleFromSession();
            m_statusMessage = "已在线连接：" + r.user.username;
            ToastManager::Instance().Show("欢迎回来，" + r.user.username, ToastType::Success, 2.8f);
        }
        else
        {
            m_statusMessage = r.error.empty() ? "认证请求未通过" : r.error;
        }
        UpdateControlLayout();
    };

    m_btnGuest = MakeDrawerBtn({ 0.673f, 0.415f, 0.309f, 0.038f }, "一键创建访客通行证", m_font, ButtonVariant::Accent,
        [this, onAuthDone]()
        {
            if (m_busy) return;
            auto& client = sakura::net::APIClient::GetInstance();
            client.SetServerUrl(m_inputServer->GetText());
            m_busy = true;
            m_statusMessage = "正在创建访客身份...";
            UpdateControlLayout();
            auto alive = m_alive;
            client.LoginGuestAsync(m_inputUsername->GetText(), [alive, onAuthDone](sakura::net::AuthResult r)
            { if (*alive) onAuthDone(r); });
        });

    m_btnUpgradeGuest = MakeDrawerBtn({ 0.673f, 0.415f, 0.309f, 0.038f }, "升级为正式账号（无损保留战绩）", m_font, ButtonVariant::Primary,
        [this]()
        {
            if (m_busy) return;
            const std::string uname = m_inputUsername ? m_inputUsername->GetText() : "";
            const std::string pwd   = m_inputPassword ? m_inputPassword->GetText() : "";
            if (uname.size() < 2) { m_statusMessage = "请输入 2~24 字符的期望用户名"; return; }
            if (pwd.size() < 6)   { m_statusMessage = "请设置至少 6 位登录密码"; return; }
            const bool rememberOn = m_toggleRememberLogin ? m_toggleRememberLogin->IsOn() : true;
            auto& client = sakura::net::APIClient::GetInstance();
            client.SetServerUrl(m_inputServer->GetText());
            client.SetRememberPassword(rememberOn, pwd);
            m_busy = true;
            m_statusMessage = "正在原地转正并绑定全部成绩...";
            UpdateControlLayout();
            auto alive = m_alive;
            client.UpgradeGuestAsync(uname, pwd, [this, alive](sakura::net::AuthResult r)
            {
                if (!*alive) return;
                m_busy = false;
                RefreshSavedSlots();
                if (r.ok)
                {
                    if (m_inputUsername) m_inputUsername->SetText(r.user.username);
                    if (m_inputPassword) m_inputPassword->SetText("");
                    SyncRememberToggleFromSession();
                    m_statusMessage = "已转正为正式账号：" + r.user.username;
                    ToastManager::Instance().Show("访客转正成功！战绩与 Rating 已完整保留", ToastType::Success, 3.4f);
                }
                else
                {
                    m_statusMessage = r.error.empty() ? "升级正式账号失败" : r.error;
                }
                UpdateControlLayout();
            });
        });

    m_btnUpgradeGuest->SetIcon(IconId::Sparkle, 0.46f);

    m_btnToggleChangePwd = MakeDrawerBtn({ 0.673f, 0.415f, 0.309f, 0.038f }, "修改登录密码", m_font, ButtonVariant::Accent,
        [this]()
        {
            if (m_busy) return;
            m_changePwdMode = !m_changePwdMode;
            if (m_inputPassword)    m_inputPassword->SetText("");
            if (m_inputNewPassword) m_inputNewPassword->SetText("");
            m_statusMessage = m_changePwdMode ? "请输入旧密码与至少 6 位新密码" : "";
            UpdateControlLayout();
        });

    m_btnSubmitNewPwd = MakeDrawerBtn({ 0.673f, 0.436f, 0.309f, 0.038f }, "确认修改密码", m_font, ButtonVariant::Primary,
        [this]()
        {
            if (m_busy) return;
            const std::string oldP = m_inputPassword ? m_inputPassword->GetText() : "";
            const std::string newP = m_inputNewPassword ? m_inputNewPassword->GetText() : "";
            if (oldP.empty() || newP.size() < 6) { m_statusMessage = "请输入旧密码及至少 6 位新密码"; return; }
            m_busy = true;
            m_statusMessage = "正在校验并更新密码...";
            UpdateControlLayout();
            auto alive = m_alive;
            sakura::net::APIClient::GetInstance().ChangePasswordAsync(oldP, newP, [this, alive](sakura::net::AuthResult r)
            {
                if (!*alive) return;
                m_busy = false;
                RefreshSavedSlots();
                if (r.ok)
                {
                    m_changePwdMode = false;
                    if (m_inputPassword)    m_inputPassword->SetText("");
                    if (m_inputNewPassword) m_inputNewPassword->SetText("");
                    SyncRememberToggleFromSession();
                    m_statusMessage = "密码已更新，双令牌已轮换";
                    ToastManager::Instance().Show("密码修改成功", ToastType::Success, 3.0f);
                }
                else
                {
                    m_statusMessage = r.error.empty() ? "修改密码失败" : r.error;
                }
                UpdateControlLayout();
            });
        });

    m_btnLogin = MakeDrawerBtn({ 0.673f, 0.460f, 0.150f, 0.037f }, "登录账号", m_font, ButtonVariant::Primary,
        [this, onAuthDone]()
        {
            if (m_busy) return;
            const std::string uname = m_inputUsername ? m_inputUsername->GetText() : "";
            const std::string pwd   = m_inputPassword ? m_inputPassword->GetText() : "";
            const bool rememberOn   = m_toggleRememberLogin ? m_toggleRememberLogin->IsOn() : true;
            auto& client = sakura::net::APIClient::GetInstance();
            client.SetServerUrl(m_inputServer->GetText());
            client.SetRememberPassword(rememberOn, pwd);
            m_busy = true;
            m_statusMessage = "正在登录验证...";
            UpdateControlLayout();
            auto alive = m_alive;
            client.LoginWithRememberAsync(uname, pwd, rememberOn,
                [alive, onAuthDone](sakura::net::AuthResult r) { if (*alive) onAuthDone(r); });
        });

    m_btnRegister = MakeDrawerBtn({ 0.832f, 0.460f, 0.150f, 0.037f }, "注册账号", m_font, ButtonVariant::Secondary,
        [this, onAuthDone]()
        {
            if (m_busy) return;
            const std::string uname = m_inputUsername ? m_inputUsername->GetText() : "";
            const std::string pwd   = m_inputPassword ? m_inputPassword->GetText() : "";
            const bool rememberOn   = m_toggleRememberLogin ? m_toggleRememberLogin->IsOn() : true;
            auto& client = sakura::net::APIClient::GetInstance();
            client.SetServerUrl(m_inputServer->GetText());
            client.SetRememberPassword(rememberOn, pwd);
            m_busy = true;
            m_statusMessage = "正在创建新账号...";
            UpdateControlLayout();
            auto alive = m_alive;
            client.RegisterAsync(uname, pwd,
                [alive, onAuthDone](sakura::net::AuthResult r) { if (*alive) onAuthDone(r); });
        });

    m_btnToggleChangePwd->SetIcon(IconId::Sparkle, 0.46f);

    m_btnCloudSync = MakeDrawerBtn({ 0.673f, 0.505f, 0.309f, 0.037f }, "立即同步云端存档", m_font, ButtonVariant::Secondary,
        [this]()
        {
            auto& client = sakura::net::APIClient::GetInstance();
            if (!client.IsAuthenticated())
            {
                m_statusMessage = "请先登录在线账号后再同步云存档";
                return;
            }
            m_statusMessage = "正在与云端幂等合并成绩与成就...";
            auto alive = m_alive;
            client.SyncCloudSaveAsync([this, alive](sakura::net::CloudSyncResult res)
            {
                if (!*alive) return;
                if (res.ok)
                {
                    m_statusMessage = "云同步完成：推送 " + std::to_string(res.scoresPushed) + " 项 / 拉取 " + std::to_string(res.scoresPulled + res.achievementsPulled) + " 项";
                    ToastManager::Instance().Show(m_statusMessage, ToastType::Success, 3.2f);
                }
                else
                {
                    m_statusMessage = "云同步暂不可用：" + res.error;
                }
            });
        });

    m_btnCloudSync->SetIcon(IconId::SyncSpin, 0.46f);

    m_btnLogout = MakeDrawerBtn({ 0.673f, 0.549f, 0.150f, 0.037f }, "退出登录", m_font, ButtonVariant::Danger,
        [this]()
        {
            if (m_busy) return;
            m_busy = true;
            m_changePwdMode = false;
            m_statusMessage = "正在注销会话...";
            UpdateControlLayout();
            auto alive = m_alive;
            sakura::net::APIClient::GetInstance().LogoutAsync([this, alive]()
            {
                if (!*alive) return;
                m_busy = false;
                if (m_inputPassword)    m_inputPassword->SetText("");
                if (m_inputNewPassword) m_inputNewPassword->SetText("");
                RefreshSavedSlots();
                SyncRememberToggleFromSession();
                m_statusMessage = "已退出当前在线账号";
                UpdateControlLayout();
            });
        });

    m_btnClose = MakeDrawerBtn({ 0.832f, 0.549f, 0.150f, 0.037f }, "收起面板", m_font, ButtonVariant::Secondary,
        [this]() { Close(); });
}

void AccountDrawer::UpdateControlLayout()
{
    EnsureControls();
    const auto dr   = DrawerRect();
    const float x0  = dr.x + 0.018f;
    const float w   = dr.width - 0.036f;
    const float hw  = (w - 0.009f) * 0.5f;
    const auto& api = sakura::net::APIClient::GetInstance();
    const auto st   = api.GetAuthState();
    const auto user = api.GetCurrentUser();
    const bool authed     = (st == sakura::net::AuthState::AuthenticatedOnline || st == sakura::net::AuthState::AuthenticatedOffline);
    const bool showNewPwd = (m_changePwdMode && authed && !user.isGuest);

    m_inputServer->SetBounds({ x0, 0.215f, w, 0.036f });
    m_inputUsername->SetBounds({ x0, 0.273f, w, 0.036f });
    m_inputPassword->SetBounds({ x0, 0.331f, w, 0.036f });
    m_inputNewPassword->SetBounds({ x0, 0.389f, w, 0.036f });
    m_inputNewPassword->SetVisible(showNewPwd);

    if (m_toggleRememberLogin)
    {
        m_toggleRememberLogin->SetBounds({ x0 + w - 0.044f, 0.375f, 0.044f, 0.032f });
        m_toggleRememberLogin->SetVisible(!showNewPwd);
        m_toggleRememberLogin->SetEnabled(!m_busy);
    }

    const float btnBaseY = showNewPwd ? 0.436f : 0.415f;
    if (showNewPwd)
    {
        m_btnGuest->SetVisible(false);
        m_btnUpgradeGuest->SetVisible(false);
        m_btnLogin->SetVisible(false);
        m_btnRegister->SetVisible(false);
        m_btnSubmitNewPwd->SetBounds({ x0, btnBaseY, hw, 0.038f });
        m_btnSubmitNewPwd->SetVisible(true);
        m_btnSubmitNewPwd->SetEnabled(!m_busy);
        m_btnToggleChangePwd->SetBounds({ x0 + hw + 0.009f, btnBaseY, hw, 0.038f });
        m_btnToggleChangePwd->SetText("取消改密");
        m_btnToggleChangePwd->SetIcon(IconId::Close, 0.44f);
        m_btnToggleChangePwd->SetVisible(true);
        m_btnToggleChangePwd->SetEnabled(!m_busy);
    }
    else if (authed && user.isGuest)
    {
        m_btnGuest->SetVisible(false);
        m_btnToggleChangePwd->SetVisible(false);
        m_btnSubmitNewPwd->SetVisible(false);
        m_btnUpgradeGuest->SetBounds({ x0, btnBaseY, w, 0.038f });
        m_btnUpgradeGuest->SetVisible(true);
        m_btnUpgradeGuest->SetEnabled(!m_busy);
        m_btnLogin->SetBounds({ x0, btnBaseY + 0.045f, hw, 0.037f });
        m_btnLogin->SetText("切换登录");
        m_btnLogin->SetVisible(true);
        m_btnLogin->SetEnabled(!m_busy);
        m_btnRegister->SetBounds({ x0 + hw + 0.009f, btnBaseY + 0.045f, hw, 0.037f });
        m_btnRegister->SetText("注册新号");
        m_btnRegister->SetVisible(true);
        m_btnRegister->SetEnabled(!m_busy);
    }
    else if (authed && !user.isGuest)
    {
        m_btnGuest->SetVisible(false);
        m_btnUpgradeGuest->SetVisible(false);
        m_btnSubmitNewPwd->SetVisible(false);
        m_btnToggleChangePwd->SetBounds({ x0, btnBaseY, w, 0.038f });
        m_btnToggleChangePwd->SetText("修改登录密码");
        m_btnToggleChangePwd->SetIcon(IconId::Sparkle, 0.46f);
        m_btnToggleChangePwd->SetVisible(true);
        m_btnToggleChangePwd->SetEnabled(!m_busy);
        m_btnLogin->SetBounds({ x0, btnBaseY + 0.045f, hw, 0.037f });
        m_btnLogin->SetText("重新验证");
        m_btnLogin->SetVisible(true);
        m_btnLogin->SetEnabled(!m_busy);
        m_btnRegister->SetBounds({ x0 + hw + 0.009f, btnBaseY + 0.045f, hw, 0.037f });
        m_btnRegister->SetText("注册新号");
        m_btnRegister->SetVisible(true);
        m_btnRegister->SetEnabled(!m_busy);
    }
    else
    {
        m_btnUpgradeGuest->SetVisible(false);
        m_btnToggleChangePwd->SetVisible(false);
        m_btnSubmitNewPwd->SetVisible(false);
        m_btnGuest->SetBounds({ x0, btnBaseY, w, 0.038f });
        m_btnGuest->SetVisible(true);
        m_btnGuest->SetEnabled(!m_busy);
        m_btnLogin->SetBounds({ x0, btnBaseY + 0.045f, hw, 0.037f });
        m_btnLogin->SetText(st == sakura::net::AuthState::SessionExpired ? "验证重登" : "登录账号");
        m_btnLogin->SetVisible(true);
        m_btnLogin->SetEnabled(!m_busy);
        m_btnRegister->SetBounds({ x0 + hw + 0.009f, btnBaseY + 0.045f, hw, 0.037f });
        m_btnRegister->SetText("注册账号");
        m_btnRegister->SetVisible(true);
        m_btnRegister->SetEnabled(!m_busy);
    }

    const float syncY = showNewPwd ? (btnBaseY + 0.046f) : (btnBaseY + 0.090f);
    m_btnCloudSync->SetBounds({ x0, syncY, w, 0.037f });
    m_btnCloudSync->SetEnabled(!m_busy && authed);
    m_btnLogout->SetBounds({ x0, syncY + 0.044f, hw, 0.037f });
    m_btnLogout->SetEnabled(!m_busy && st != sakura::net::AuthState::Unauthenticated);
    m_btnClose->SetBounds({ x0 + hw + 0.009f, syncY + 0.044f, hw, 0.037f });
}

void AccountDrawer::Open()
{
    const bool wasOpen = m_open;
    EnsureControls();
    m_open          = true;
    m_busy          = false;
    m_changePwdMode = false;
    RefreshSavedSlots();
    auto& api = sakura::net::APIClient::GetInstance();
    const auto user = api.GetCurrentUser();
    m_lastState  = api.GetAuthState();
    m_lastUserId = user.id;
    m_inputServer->SetText(api.GetServerUrl());
    m_inputPassword->SetText("");
    m_inputNewPassword->SetText("");
    if (!user.username.empty())
        m_inputUsername->SetText(user.username);
    SyncRememberToggleFromSession();
    m_statusMessage = (api.GetAuthState() == sakura::net::AuthState::SessionExpired)
        ? "登录凭据已过期，请重新输入密码验证"
        : "";
    UpdateControlLayout();
    if (!wasOpen)
        sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::DrawerSlide);
}

void AccountDrawer::Close()
{
    const bool wasOpen = m_open;
    m_open          = false;
    m_changePwdMode = false;
    if (m_inputServer)      m_inputServer->SetFocused(false);
    if (m_inputUsername)    m_inputUsername->SetFocused(false);
    if (m_inputPassword)    m_inputPassword->SetFocused(false);
    if (m_inputNewPassword) m_inputNewPassword->SetFocused(false);
    if (wasOpen && *m_alive)
        sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::DrawerSlide);
}

void AccountDrawer::Toggle()
{
    if (m_open) Close();
    else Open();
}

void AccountDrawer::Update(float dt)
{
    const float target = m_open ? 1.0f : 0.0f;
    m_animProgress += (target - m_animProgress) * std::min(1.0f, dt * 16.0f);
    if (!m_open && m_animProgress < 0.005f)
    {
        m_animProgress = 0.0f;
        return;
    }

    EnsureControls();
    auto& api = sakura::net::APIClient::GetInstance();
    const auto st   = api.GetAuthState();
    const auto user = api.GetCurrentUser();
    if (st != m_lastState || user.id != m_lastUserId)
    {
        m_lastState  = st;
        m_lastUserId = user.id;
        RefreshSavedSlots();
        SyncRememberToggleFromSession();
    }
    UpdateControlLayout();

    if (!m_open)
        return;

    const auto [mx, my] = sakura::core::Input::GetMousePosition();
    m_hoveredSlot   = -1;
    m_hoveredRemove = -1;
    if (!m_busy)
    {
        for (int i = 0; i < static_cast<int>(m_savedAccounts.size()); ++i)
        {
            if (PointInRect(SavedRemoveRect(i), mx, my)) { m_hoveredRemove = i; break; }
            if (PointInRect(SavedSlotRect(i), mx, my))   { m_hoveredSlot   = i; break; }
        }
    }

    m_inputServer->Update(dt);
    m_inputUsername->Update(dt);
    m_inputPassword->Update(dt);
    if (m_inputNewPassword->IsVisible()) m_inputNewPassword->Update(dt);
    if (m_toggleRememberLogin && m_toggleRememberLogin->IsVisible()) m_toggleRememberLogin->Update(dt);
    if (m_btnGuest->IsVisible())           m_btnGuest->Update(dt);
    if (m_btnUpgradeGuest->IsVisible())    m_btnUpgradeGuest->Update(dt);
    if (m_btnToggleChangePwd->IsVisible()) m_btnToggleChangePwd->Update(dt);
    if (m_btnSubmitNewPwd->IsVisible())    m_btnSubmitNewPwd->Update(dt);
    if (m_btnLogin->IsVisible())           m_btnLogin->Update(dt);
    if (m_btnRegister->IsVisible())        m_btnRegister->Update(dt);
    m_btnCloudSync->Update(dt);
    m_btnLogout->Update(dt);
    m_btnClose->Update(dt);
}

void AccountDrawer::Render(sakura::core::Renderer& renderer)
{
    if (!IsOpen())
        return;
    EnsureControls();

    VisualStyle::DrawScrim(renderer, 0.52f * std::clamp(m_animProgress, 0.0f, 1.0f));
    const auto dr = DrawerRect();
    VisualStyle::DrawGlassCard(renderer, dr,
        { 22, 26, 50, 246 }, { 12, 16, 34, 250 },
        { 250, 216, 157, 210 }, { 246, 178, 206, 110 }, 0.016f, 0.65f);

    const float x0 = dr.x + 0.018f;
    const float w  = dr.width - 0.036f;
    VisualStyle::DrawBadgePill(renderer, { x0, 0.056f, 0.142f, 0.023f },
        "SAKURA PASSPORT", m_font, 0.012f, { 48, 36, 72, 220 }, kGold, kGold);
    renderer.DrawText(m_font, "在线账号与多端云同步", x0, 0.084f, 0.022f, kWhite);

    auto& api = sakura::net::APIClient::GetInstance();
    const auto st   = api.GetAuthState();
    const auto user = api.GetCurrentUser();
    const sakura::core::NormRect idCard{ x0, 0.116f, w, 0.074f };
    renderer.DrawRoundedGradientRect(idCard, 0.010f,
        { 32, 28, 60, 225 }, { 22, 24, 48, 225 }, { 18, 20, 40, 235 }, { 14, 18, 36, 235 });
    renderer.DrawRoundedRectOutlineGradient(idCard, 0.010f, { 250, 216, 157, 145 }, { 246, 178, 206, 65 }, 0.0012f);

    IconId stIcon = IconId::OfflineRing;
    std::string stText = "未登录 · 支持访客秒进或注册正式账号";
    sakura::core::Color stCol = kDim;
    if (st == sakura::net::AuthState::AuthenticatedOnline)
    {
        stIcon = IconId::OnlineDot;
        stText = "在线已连接  ·  " + (user.isGuest ? std::string("访客通行证") : std::string("正式认证账号"));
        stCol  = kMint;
    }
    else if (st == sakura::net::AuthState::AuthenticatedOffline)
    {
        stIcon = IconId::OfflineRing;
        stText = "离线保活中  ·  DPAPI 本地加密凭据已保护";
        stCol  = kGold;
    }
    else if (st == sakura::net::AuthState::SessionExpired)
    {
        stIcon = IconId::Warning;
        stText = "凭据已过期  ·  请重新输入密码验证";
        stCol  = kCoral;
    }
    const auto stIconSq = UIIcon::ComputeSquareDestRect(
        renderer, { x0 + 0.011f, 0.123f, 0.016f, 0.019f }, 0.78f);
    UIIcon::Draw(renderer, stIcon, { x0 + 0.011f, stIconSq.y, stIconSq.width, stIconSq.height }, stCol, 1.0f);
    const float stTextX = x0 + 0.011f + stIconSq.width + 0.005f;
    VisualStyle::DrawTextFit(renderer, m_font, stText, stTextX, 0.125f, 0.0132f, (x0 + w - 0.012f) - stTextX, stCol);

    if (!user.username.empty())
    {
        const std::string badge = user.danBadge.empty() ? "" : ("[" + user.danBadge + "] ");
        const std::string namePart = badge + user.username + "  ·";
        const std::string ratingStr = sakura::game::PPCalculator::FormatRating(user.sakuraRating);
        const auto starSq = UIIcon::ComputeSquareDestRect(
            renderer, { x0 + 0.012f, 0.151f, 0.022f, 0.022f }, 0.78f);
        const float starGap = 0.004f;
        const float ratingW = renderer.MeasureTextWidth(m_font, ratingStr, 0.0180f);
        const float innerW = w - 0.024f;
        const float maxNameW = std::max(0.03f, innerW - (starSq.width + starGap + ratingW + 0.005f));
        const float actualNameW = std::min(maxNameW, renderer.MeasureTextWidth(m_font, namePart, 0.0180f));

        VisualStyle::DrawTextFit(renderer, m_font, namePart, x0 + 0.012f, 0.153f, 0.0180f, maxNameW, kGold);
        const float starX = x0 + 0.012f + actualNameW + 0.005f;
        UIIcon::Draw(renderer, IconId::StarFilled, { starX, starSq.y, starSq.width, starSq.height }, kGold, 1.0f);
        VisualStyle::DrawTextFit(renderer, m_font, ratingStr,
            starX + starSq.width + starGap, 0.153f, 0.0180f,
            std::max(0.01f, (x0 + w - 0.012f) - (starX + starSq.width + starGap)), kGold);
    }
    else
    {
        renderer.DrawText(m_font, "登录后开启全球榜、市场评分与云端存档", x0 + 0.012f, 0.157f, 0.0142f, kPink);
    }

    renderer.DrawText(m_font, "服务器地址", x0, 0.198f, 0.0125f, kDim);
    renderer.DrawText(m_font, "用户名 / 昵称", x0, 0.256f, 0.0125f, kDim);
    renderer.DrawText(m_font, m_changePwdMode ? "当前旧密码" : "登录密码", x0, 0.314f, 0.0125f, kDim);
    if (m_inputNewPassword->IsVisible())
        renderer.DrawText(m_font, "设置新密码", x0, 0.372f, 0.0125f, kGold);

    m_inputServer->Render(renderer);
    m_inputUsername->Render(renderer);
    m_inputPassword->Render(renderer);
    if (m_inputNewPassword->IsVisible()) m_inputNewPassword->Render(renderer);
    if (m_toggleRememberLogin && m_toggleRememberLogin->IsVisible())
    {
        VisualStyle::DrawTextFit(
            renderer, m_font, "记住登录（过期自动重登）",
            x0, 0.383f, 0.0136f, w - 0.052f,
            m_toggleRememberLogin->IsOn() ? kWhite : kDim);
        m_toggleRememberLogin->Render(renderer);
    }
    if (m_btnGuest->IsVisible())           m_btnGuest->Render(renderer);
    if (m_btnUpgradeGuest->IsVisible())    m_btnUpgradeGuest->Render(renderer);
    if (m_btnToggleChangePwd->IsVisible()) m_btnToggleChangePwd->Render(renderer);
    if (m_btnSubmitNewPwd->IsVisible())    m_btnSubmitNewPwd->Render(renderer);
    if (m_btnLogin->IsVisible())           m_btnLogin->Render(renderer);
    if (m_btnRegister->IsVisible())        m_btnRegister->Render(renderer);
    m_btnCloudSync->Render(renderer);
    m_btnLogout->Render(renderer);
    m_btnClose->Render(renderer);

    if (!m_statusMessage.empty())
    {
        VisualStyle::DrawTextFit(renderer, m_font, m_statusMessage, x0, 0.652f, 0.0140f, w, kPink);
    }

    VisualStyle::DrawGildedDivider(renderer, x0, x0 + w, 0.692f, 0.68f);
    renderer.DrawText(m_font, "SAVED ACCOUNTS · 最近登录槽位 (免密快切)", x0, 0.702f, 0.0125f, kDim);
    if (m_savedAccounts.empty())
    {
        renderer.DrawText(m_font, "暂无已保存的本机加密会话槽位", x0, 0.740f, 0.014f, kDim);
    }
    else
    {
        for (int i = 0; i < static_cast<int>(m_savedAccounts.size()); ++i)
        {
            const auto& acc = m_savedAccounts[static_cast<std::size_t>(i)];
            const auto sr   = SavedSlotRect(i);
            const auto rr   = SavedRemoveRect(i);
            const bool active = (!user.id.empty() && acc.userId == user.id);
            const bool hov    = (i == m_hoveredSlot);
            renderer.DrawRoundedRect(sr, 0.008f,
                active ? sakura::core::Color{ 70, 44, 82, 228 }
                       : (hov ? sakura::core::Color{ 36, 44, 74, 220 } : sakura::core::Color{ 18, 22, 42, 205 }),
                true);
            renderer.DrawRoundedRectOutlineGradient(sr, 0.008f,
                active ? kGold : (hov ? kPink : sakura::core::Color{ 150, 160, 200, 70 }),
                { 110, 120, 160, 35 }, 0.0010f);
            const std::string badgePrefix = acc.danBadge.empty() ? "" : ("[" + acc.danBadge + "] ");
            const std::string slotName = badgePrefix + acc.username;
            const std::string slotRating = sakura::game::PPCalculator::FormatRating(acc.sakuraRating);
            const sakura::core::Color slotTextCol = active ? kGold : kWhite;
            const float slotAvailW = sr.width - 0.112f;
            const auto slotStarSq = UIIcon::ComputeSquareDestRect(
                renderer, { sr.x, sr.y + 0.008f, 0.018f, sr.height - 0.016f }, 0.72f);
            const float slotStarGap = 0.003f;
            const float slotRatingW = renderer.MeasureTextWidth(m_font, slotRating, 0.0142f);
            const float maxSlotNameW = std::max(0.02f, slotAvailW - (slotStarSq.width + slotStarGap + slotRatingW + 0.005f));
            const float actualSlotNameW = std::min(maxSlotNameW, renderer.MeasureTextWidth(m_font, slotName, 0.0142f));

            VisualStyle::DrawTextFit(renderer, m_font, slotName, sr.x + 0.010f, sr.y + 0.009f, 0.0142f, maxSlotNameW, slotTextCol);
            const float slotStarX = sr.x + 0.010f + actualSlotNameW + 0.005f;
            UIIcon::Draw(renderer, IconId::StarFilled, { slotStarX, slotStarSq.y, slotStarSq.width, slotStarSq.height }, kGold, 1.0f);
            VisualStyle::DrawTextFit(renderer, m_font, slotRating,
                slotStarX + slotStarSq.width + slotStarGap, sr.y + 0.009f, 0.0142f,
                std::max(0.01f, (sr.x + 0.010f + slotAvailW) - (slotStarX + slotStarSq.width + slotStarGap)),
                active ? kGold : kWhite);

            const bool autoRenew = !acc.encryptedRefreshToken.empty() || acc.rememberPassword;
            const std::string statusTag = acc.isGuest ? "访客" : (autoRenew ? "自动续期" : "需验证");
            const sakura::core::Color statusCol = acc.isGuest ? kGold : (autoRenew ? kMint : kCoral);
            const sakura::core::NormRect tagRect{ sr.x + sr.width - 0.096f, sr.y + 0.006f, 0.060f, 0.026f };
            VisualStyle::DrawBadgePill(renderer, tagRect, statusTag, m_font, 0.0112f,
                { 24, 30, 54, 210 }, statusCol.WithAlpha(175), statusCol);

            VisualStyle::DrawBadgePill(renderer, rr, "", m_font, 0.014f,
                i == m_hoveredRemove ? sakura::core::Color{ 110, 38, 56, 235 } : sakura::core::Color{ 32, 36, 58, 195 },
                i == m_hoveredRemove ? kCoral : kDim,
                i == m_hoveredRemove ? kCoral : kDim,
                IconId::Close);
        }
    }
}

bool AccountDrawer::HandleEvent(const SDL_Event& event)
{
    if (!m_open)
        return false;
    EnsureControls();

    const bool typing = m_inputServer->IsFocused() || m_inputUsername->IsFocused() ||
                        m_inputPassword->IsFocused() || (m_inputNewPassword->IsVisible() && m_inputNewPassword->IsFocused());
    if (event.type == SDL_EVENT_KEY_DOWN && event.key.scancode == SDL_SCANCODE_ESCAPE && !typing)
    {
        Close();
        return true;
    }

    if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT)
    {
        const auto [mx, my] = sakura::core::Input::GetMousePosition();
        const auto dr = DrawerRect();
        if (mx < dr.x && my > kDrawerTopY)
        {
            Close();
            return true;
        }
        if (!m_busy)
        {
            for (int i = 0; i < static_cast<int>(m_savedAccounts.size()); ++i)
            {
                if (PointInRect(SavedRemoveRect(i), mx, my))
                {
                    sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
                    sakura::net::APIClient::GetInstance().RemoveSavedAccount(m_savedAccounts[static_cast<std::size_t>(i)].userId);
                    RefreshSavedSlots();
                    m_statusMessage = "已移除本地保存的账号槽位";
                    return true;
                }
                if (PointInRect(SavedSlotRect(i), mx, my))
                {
                    sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
                    const std::string uid  = m_savedAccounts[static_cast<std::size_t>(i)].userId;
                    const std::string name = m_savedAccounts[static_cast<std::size_t>(i)].username;
                    m_busy = true;
                    m_statusMessage = "正在切换至账号：" + name + "...";
                    UpdateControlLayout();
                    auto alive = m_alive;
                    sakura::net::APIClient::GetInstance().SwitchSavedAccountAsync(uid, [this, alive, name](sakura::net::AuthResult r)
                    {
                        if (!*alive) return;
                        m_busy = false;
                        RefreshSavedSlots();
                        if (r.ok)
                        {
                            m_inputServer->SetText(sakura::net::APIClient::GetInstance().GetServerUrl());
                            m_inputUsername->SetText(r.user.username);
                            if (m_inputPassword)    m_inputPassword->SetText("");
                            if (m_inputNewPassword) m_inputNewPassword->SetText("");
                            SyncRememberToggleFromSession();
                            m_statusMessage = "已切换账号：" + r.user.username;
                            ToastManager::Instance().Show("已切换至 " + r.user.username, ToastType::Success, 2.5f);
                        }
                        else
                        {
                            m_inputUsername->SetText(name);
                            m_inputPassword->SetFocused(true);
                            SyncRememberToggleFromSession();
                            m_statusMessage = r.error.empty() ? "会话已过期，请输入密码验证" : r.error;
                        }
                        UpdateControlLayout();
                    });
                    return true;
                }
            }
        }
    }

    bool consumed = false;
    consumed = m_inputServer->HandleEvent(event) || consumed;
    consumed = m_inputUsername->HandleEvent(event) || consumed;
    consumed = m_inputPassword->HandleEvent(event) || consumed;
    if (m_inputNewPassword->IsVisible())
        consumed = m_inputNewPassword->HandleEvent(event) || consumed;
    if (consumed && (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_TEXT_INPUT || event.type == SDL_EVENT_TEXT_EDITING))
        return true;

    if (m_toggleRememberLogin && m_toggleRememberLogin->IsVisible())
    {
        if (m_toggleRememberLogin->HandleEvent(event))
        {
            sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
            return true;
        }
        if (!m_busy && event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT)
        {
            const auto [mx, my] = sakura::core::Input::GetMousePosition();
            const auto tb = m_toggleRememberLogin->GetBounds();
            const auto dr = DrawerRect();
            const sakura::core::NormRect labelHitRect{ dr.x + 0.018f, tb.y, tb.x - (dr.x + 0.018f), tb.height };
            if (PointInRect(labelHitRect, mx, my))
            {
                sakura::audio::AudioManager::GetInstance().PlayUISFX(sakura::audio::UISFXType::ButtonClick);
                const bool nextVal = !m_toggleRememberLogin->IsOn();
                m_toggleRememberLogin->SetOn(nextVal, true);
                OnRememberToggleChanged(nextVal);
                return true;
            }
        }
    }

    if (m_btnGuest->IsVisible()           && m_btnGuest->HandleEvent(event))           return true;
    if (m_btnUpgradeGuest->IsVisible()    && m_btnUpgradeGuest->HandleEvent(event))    return true;
    if (m_btnToggleChangePwd->IsVisible() && m_btnToggleChangePwd->HandleEvent(event)) return true;
    if (m_btnSubmitNewPwd->IsVisible()    && m_btnSubmitNewPwd->HandleEvent(event))    return true;
    if (m_btnLogin->IsVisible()           && m_btnLogin->HandleEvent(event))           return true;
    if (m_btnRegister->IsVisible()        && m_btnRegister->HandleEvent(event))        return true;
    if (m_btnCloudSync->HandleEvent(event)) return true;
    if (m_btnLogout->HandleEvent(event))    return true;
    if (m_btnClose->HandleEvent(event))     return true;

    return true; // Modal drawer blocks click-through to underlying scene
}

} // namespace sakura::ui
