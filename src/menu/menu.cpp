/*
 * ============================================================================
 *  IMGUI MENÜ - Otomatik Adres Tarayıcı
 *  ● Yeşil = bulundu   ● Kırmızı = bulunamadı
 *  Scanner tab: hex adresler, pointer zincirleri, statik bellek dökümü
 * ============================================================================
 */

#include "menu.h"
#include "../../libs/imgui/imgui.h"
#include "../game/game_manager.h"
#include "../config.h"
#include "../game/global_chat.h"
#include "../game/SchweizHook_features.h"
#include "../game/save_transfer.h"
#include "../memory/disassembler.h"
#include "../memory/runtime_dumper.h"
#include "../resources/resource_ids.h"
#include "video_player.h"
#include <commdlg.h> // GetOpenFileNameA - dosya secme dialog'u (Gozat)
#pragma comment(lib, "comdlg32.lib")
#include <cctype>
#include <thread>
#include <string>
#include <vector>

// Avatar Header and DX11 Includes
#include "../hooks/dx11_hook.h"
#include "avatars.h"
#include "avatar_poluxxx.h"
#include <vector>
#include "flags.h"
#include "logo_ellie.h"
#include <d3d11.h>


// Yardımcı: Durum noktası
static void StatusDot(GameManager::AddressStatus status) {
  if (status == GameManager::AddressStatus::FOUND)
    ImGui::TextColored(ImVec4(0.0f, 1.0f, 0.0f, 1.0f), "[OK]");
  else if (status == GameManager::AddressStatus::NOT_FOUND)
    ImGui::TextColored(ImVec4(1.0f, 0.0f, 0.0f, 1.0f), "[X]");
  else
    ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "[?]");
}

static void RenderLobbyTab();
static void RenderInGameTab();

static void RenderThemeTab();
static void RenderTrollTab();
static void RenderEventTab();
static void RenderGlobalChatTab();
static void RenderFileTransferTab();
void RenderChatNotifications();

// Avatar Textures
static ID3D11ShaderResourceView *g_pTextureFlagTR = nullptr;
static ID3D11ShaderResourceView *g_pTextureFlagEN = nullptr;
static ID3D11ShaderResourceView *g_pTextureEllieLogo = nullptr;
static ID3D11ShaderResourceView *g_pTextureSchweiz = nullptr;
static ID3D11ShaderResourceView *g_pTextureElsahur = nullptr;
static ID3D11ShaderResourceView *g_pTextureAd = nullptr;
static ID3D11ShaderResourceView *g_pTextureEllowfen = nullptr;
static ID3D11ShaderResourceView *g_pTextureKennedy = nullptr;
static ID3D11ShaderResourceView *g_pTextureSilver = nullptr;
// Poluxxx animation frames (avatar_poluxxx.h iceri aktarilan sabit RGBA byte'lar)
static std::vector<ID3D11ShaderResourceView*> g_poluxxxFrames;
static bool g_texturesLoaded = false;
static ID3D11ShaderResourceView *g_pTexturePoluxxx = nullptr; // eski API uyumu icin (ilk frame)

static bool LoadTextureFromMemory(const unsigned char *image_data,
                                  int image_width, int image_height,
                                  ID3D11ShaderResourceView **out_srv) {
  ID3D11Device *device = DX11Hook::GetDevice();
  if (!device)
    return false;

  D3D11_TEXTURE2D_DESC desc;
  ZeroMemory(&desc, sizeof(desc));
  desc.Width = image_width;
  desc.Height = image_height;
  desc.MipLevels = 1;
  desc.ArraySize = 1;
  desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.Usage = D3D11_USAGE_DEFAULT;
  desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
  desc.CPUAccessFlags = 0;

  ID3D11Texture2D *pTexture = NULL;
  D3D11_SUBRESOURCE_DATA subResource;
  subResource.pSysMem = image_data;
  subResource.SysMemPitch = desc.Width * 4;
  subResource.SysMemSlicePitch = 0;
  device->CreateTexture2D(&desc, &subResource, &pTexture);

  if (pTexture == NULL)
    return false;

  D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc;
  ZeroMemory(&srvDesc, sizeof(srvDesc));
  srvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
  srvDesc.Texture2D.MipLevels = desc.MipLevels;
  srvDesc.Texture2D.MostDetailedMip = 0;
  device->CreateShaderResourceView(pTexture, &srvDesc, out_srv);
  pTexture->Release();

  return true;
}

static void LoadAvatars() {
  if (g_texturesLoaded)
    return;
  LoadTextureFromMemory(flag_tr_rgba, 48, 32, &g_pTextureFlagTR);
  LoadTextureFromMemory(flag_en_rgba, 48, 32, &g_pTextureFlagEN);
  LoadTextureFromMemory(logo_ellie, 100, 100, &g_pTextureEllieLogo);
  LoadTextureFromMemory(avatar_schweiz, AVATAR_SIZE, AVATAR_SIZE,
                        &g_pTextureSchweiz);
  LoadTextureFromMemory(avatar_elsahur, AVATAR_SIZE, AVATAR_SIZE,
                        &g_pTextureElsahur);
  LoadTextureFromMemory(avatar_ad, AVATAR_SIZE, AVATAR_SIZE, &g_pTextureAd);
  LoadTextureFromMemory(avatar_ellowfen, AVATAR_SIZE, AVATAR_SIZE,
                        &g_pTextureEllowfen);
  LoadTextureFromMemory(avatar_kennedy, AVATAR_SIZE, AVATAR_SIZE,
                        &g_pTextureKennedy);
  LoadTextureFromMemory(avatar_silver, AVATAR_SIZE, AVATAR_SIZE,
                        &g_pTextureSilver);
  // Poluxxx animated webp — 42 frame, 64x64 RGBA
  g_poluxxxFrames.clear();
  for (int f = 0; f < POLUXXX_FRAME_COUNT; f++) {
    ID3D11ShaderResourceView* srv = nullptr;
    if (LoadTextureFromMemory(avatar_poluxxx_frames[f],
                              POLUXXX_FRAME_SIZE, POLUXXX_FRAME_SIZE, &srv) && srv) {
      g_poluxxxFrames.push_back(srv);
    }
  }
  if (!g_poluxxxFrames.empty()) g_pTexturePoluxxx = g_poluxxxFrames[0];
  g_texturesLoaded = true;
}

static void RenderCreditLine(ID3D11ShaderResourceView *tex, const char *title,
                             const char *tagText, ImVec4 tagColor,
                             const char *name) {
  float cursorY = ImGui::GetCursorPosY();
  if (tex) {
    // Gercek yuvarlak profil: AddImageRounded rounding=16 (size/2) -> tam daire
    ImVec2 imgPos = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddImageRounded((ImTextureID)tex,
                       imgPos, ImVec2(imgPos.x + 32, imgPos.y + 32),
                       ImVec2(0, 0), ImVec2(1, 1),
                       IM_COL32_WHITE, 16.0f,
                       ImDrawFlags_RoundCornersAll);
    // Ince beyaz border
    ImVec2 center(imgPos.x + 16, imgPos.y + 16);
    dl->AddCircle(center, 15.5f, IM_COL32(255, 255, 255, 200), 32, 1.5f);
    // ImGui'nin layout imleci ilerlesin diye dummy
    ImGui::Dummy(ImVec2(32, 32));
    ImGui::SameLine(0, 15.0f);
  }
  
  // Center text vertically with the 32px portrait
  ImGui::SetCursorPosY(cursorY + 8.0f);
  
  // Draw the tag slightly higher
  ImGui::SetCursorPosY(cursorY + 5.0f);
  ImGui::TextColored(tagColor, "%s", tagText);
  
  ImGui::SameLine(0, 5.0f);
  
  // Draw the name at the original height (3 pixels lower than tag)
  ImGui::SetCursorPosY(cursorY + 8.0f);
  ImGui::Text("%s", name);
  
  // Reset Y for the next credit line
  ImGui::SetCursorPosY(cursorY + 36.0f);
  ImGui::Dummy(ImVec2(0.0f, 0.0f)); // Extends the boundary for ImGui internally
}

static bool CustomToggle(const char *label, bool *v) {
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImDrawList *draw_list = ImGui::GetWindowDrawList();

  float height = ImGui::GetFrameHeight() * 0.9f;
  float width = height * 1.9f;
  float radius = height * 0.50f;

  ImGui::InvisibleButton(label, ImVec2(width, height));
  bool clicked = ImGui::IsItemClicked();
  if (clicked)
    *v = !*v;
  bool hovered = ImGui::IsItemHovered();

  ImU32 col_bg =
      hovered
          ? (*v ? IM_COL32(35, 120, 220, 255) : IM_COL32(110, 110, 110, 255))
          : (*v ? IM_COL32(30, 144, 255, 255) : IM_COL32(70, 70, 70, 255));
  draw_list->AddRectFilled(p, ImVec2(p.x + width, p.y + height), col_bg,
                           height * 0.5f);

  float t = *v ? 1.0f : 0.0f;
  float center_x = p.x + radius + t * (width - radius * 2.0f);
  draw_list->AddCircleFilled(ImVec2(center_x, p.y + radius), radius - 1.5f,
                             IM_COL32(255, 255, 255, 255));

  if (label[0] != '#' && label[1] != '#') {
    ImGui::SameLine();
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (height * 0.1f));
    ImGui::Text("%s", label);
  }
  return clicked;
}

static bool CustomSpeedSlider(const char *label, float *v, float v_min,
                              float v_max, const char *format) {
  bool changed = false;
  ImGui::PushID(label);

  ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "%s", label);
  ImGui::Spacing();

  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.15f, 0.2f, 1.0f));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);

  if (ImGui::Button("-", ImVec2(28, 28))) {
    *v -= 0.1f;
    changed = true;
  }

  ImGui::SameLine();
  ImGui::SetNextItemWidth(180);
  // Yalnizca cubugu cizmek ve metni kaldirip ozel gostermek icin gizli yazi
  // kullaniyoruz
  if (ImGui::SliderFloat("##s", v, v_min, v_max, format))
    changed = true;

  ImGui::SameLine();
  if (ImGui::Button("+", ImVec2(28, 28))) {
    *v += 0.1f;
    changed = true;
  }

  ImGui::PopStyleVar();
  ImGui::PopStyleColor();

  if (*v < v_min)
    *v = v_min;
  if (*v > v_max)
    *v = v_max;

  ImGui::PopID();
  return changed;
}

static bool CustomSidebarBtn(const char *label, bool active, const ImVec2 &size,
                             int iconType) {
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImDrawList *draw = ImGui::GetWindowDrawList();

  if (active)
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.12f, 0.15f, 0.22f, 1.0f));
  else
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));

  bool clicked = ImGui::Button(label, size);
  if (active || clicked)
    ImGui::PopStyleColor();
  else
    ImGui::PopStyleColor();

  // Draw slim vertical premium indicator
  float h = size.y;
  if (active) {
    draw->AddRectFilled(ImVec2(p.x, p.y + (h * 0.1f)),
                        ImVec2(p.x + 3.0f, p.y + (h * 0.9f)),
                        ImColor(0.2f, 0.6f, 1.0f, 1.0f));
  }

  // YENI: Özel Çizim Vektör Simgeler (İnce, Modern ve Kaliteli)
  ImVec2 center = ImVec2(p.x + 24.0f, p.y + size.y / 2.0f);
  ImColor iconCol = active ? ImColor(0.2f, 0.6f, 1.0f, 1.0f)
                           : ImColor(0.5f, 0.5f, 0.55f, 1.0f);

  if (iconType == 0) { // Lobi (3 Kafadar / Player Kafe Taramasi)
    // 1. Sol Arka Adam
    draw->AddCircle(ImVec2(center.x - 5, center.y - 4), 1.5f, iconCol, 12,
                    1.5f);
    draw->PathLineTo(ImVec2(center.x - 8, center.y + 3));
    draw->PathArcTo(ImVec2(center.x - 5, center.y - 1), 3.0f, 3.14f * 0.8f,
                    3.14f * 0.2f, 5);
    draw->PathLineTo(ImVec2(center.x - 2, center.y + 3));
    draw->PathStroke(iconCol, ImDrawFlags_None, 1.5f);
    // 2. Sağ Arka Adam
    draw->AddCircle(ImVec2(center.x + 5, center.y - 4), 1.5f, iconCol, 12,
                    1.5f);
    draw->PathLineTo(ImVec2(center.x + 2, center.y + 3));
    draw->PathArcTo(ImVec2(center.x + 5, center.y - 1), 3.0f, 3.14f * 0.8f,
                    3.14f * 0.2f, 5);
    draw->PathLineTo(ImVec2(center.x + 8, center.y + 3));
    draw->PathStroke(iconCol, ImDrawFlags_None, 1.5f);
    // 3. Ana Ortadaki Lider Adam (Biraz daha parlak/belirgin)
    ImColor leadCol = active ? ImColor(0.3f, 0.8f, 1.0f, 1.0f)
                             : ImColor(0.7f, 0.7f, 0.7f, 1.0f);
    draw->AddCircle(ImVec2(center.x, center.y - 1), 2.0f, leadCol, 12, 1.5f);
    draw->PathLineTo(ImVec2(center.x - 4, center.y + 6));
    draw->PathArcTo(ImVec2(center.x, center.y + 2), 4.0f, 3.14f * 0.8f,
                    3.14f * 0.2f, 5);
    draw->PathLineTo(ImVec2(center.x + 4, center.y + 6));
    draw->PathStroke(leadCol, ImDrawFlags_None, 1.5f);
  } else if (iconType == 1) { // Oyun Ici (Xbox/PS5 Gamepad)
    // Controller Gövdesi
    draw->AddRect(ImVec2(center.x - 7, center.y - 4),
                  ImVec2(center.x + 7, center.y + 4), iconCol, 3.0f,
                  ImDrawFlags_RoundCornersAll, 1.5f);
    // D-Pad (Yön tuşları)
    draw->AddLine(ImVec2(center.x - 5, center.y),
                  ImVec2(center.x - 2, center.y), iconCol, 1.0f);
    draw->AddLine(ImVec2(center.x - 3.5f, center.y - 1.5f),
                  ImVec2(center.x - 3.5f, center.y + 1.5f), iconCol, 1.0f);
    // Tuşlar (A B X Y gibi)
    draw->AddCircleFilled(ImVec2(center.x + 4, center.y - 1), 0.7f, iconCol,
                          12);
    draw->AddCircleFilled(ImVec2(center.x + 2.5f, center.y + 1), 0.7f, iconCol,
                          12);
  } else if (iconType == 2) { // Gelistiriciler (Parlayan Elmas Simgesi)
    draw->AddQuad(ImVec2(center.x, center.y - 7),
                  ImVec2(center.x + 7, center.y),
                  ImVec2(center.x, center.y + 7),
                  ImVec2(center.x - 7, center.y), iconCol, 1.5f);
    draw->AddCircle(center, 2.0f, iconCol, 12, 1.5f);
  } else if (iconType == 5) { // Lobby Spammer (Propaganda / Megafon Simgesi)
    // Koni Gövdesi
    draw->AddTriangle(ImVec2(center.x - 4, center.y),
                      ImVec2(center.x + 3, center.y - 5),
                      ImVec2(center.x + 3, center.y + 5), iconCol, 1.5f);
    // Tutamak (Kulp)
    draw->AddLine(ImVec2(center.x - 1, center.y + 2),
                  ImVec2(center.x - 1, center.y + 6), iconCol, 1.5f);
    // Çıkan Yüksek Ses Dalgaları
    draw->AddLine(ImVec2(center.x + 5, center.y - 4),
                  ImVec2(center.x + 7, center.y - 6), iconCol, 1.5f);
    draw->AddLine(ImVec2(center.x + 6, center.y),
                  ImVec2(center.x + 9, center.y), iconCol, 1.5f);
    draw->AddLine(ImVec2(center.x + 5, center.y + 4),
                  ImVec2(center.x + 7, center.y + 6), iconCol, 1.5f);
  } else if (iconType == 6) { // Global Chat (Konusma Balonlari)
    // 1. Ana Sol Balon
    draw->AddRectFilled(ImVec2(center.x - 7, center.y - 5),
                        ImVec2(center.x + 1, center.y + 1),
                        ImColor(0.2f, 0.6f, 1.0f, active ? 1.0f : 0.6f), 2.0f);
    draw->PathLineTo(ImVec2(center.x - 4, center.y + 1));
    draw->PathLineTo(ImVec2(center.x - 6, center.y + 4));
    draw->PathLineTo(ImVec2(center.x - 1, center.y + 1));
    draw->PathFillConvex(ImColor(0.2f, 0.6f, 1.0f, active ? 1.0f : 0.6f));
    // 2. Sag Ust Arka Balon (Daha karanlik, arkada)
    draw->AddRect(ImVec2(center.x - 2, center.y - 8),
                  ImVec2(center.x + 6, center.y - 2), iconCol, 2.0f,
                  ImDrawFlags_RoundCornersAll, 1.0f);
    draw->AddLine(ImVec2(center.x + 4, center.y - 2),
                  ImVec2(center.x + 6, center.y), iconCol, 1.0f);
  } else if (iconType == 7) { // Lobi Tarayici (Buyutec)
    draw->AddCircle(ImVec2(center.x - 2, center.y - 2), 3.0f, iconCol, 12,
                    1.5f);
    draw->AddLine(ImVec2(center.x + 0.5f, center.y + 0.5f),
                  ImVec2(center.x + 5, center.y + 5), iconCol, 2.0f);
  } else if (iconType == 8) { // Tema ve Arkaplan (Firca/Palet)
    draw->AddCircle(center, 4.0f, iconCol, 12, 1.5f);
    draw->AddCircleFilled(ImVec2(center.x - 2, center.y - 1), 0.7f, iconCol);
    draw->AddCircleFilled(ImVec2(center.x + 1, center.y - 2), 0.7f, iconCol);
    draw->AddCircleFilled(ImVec2(center.x + 2, center.y + 1), 0.7f, iconCol);
    draw->AddLine(ImVec2(center.x - 5, center.y + 4),
                  ImVec2(center.x - 2, center.y + 2), iconCol, 1.5f);
  } else if (iconType == 9) { // Troll (Sirit Yuz + Boynuz)
    // Yuvarlak yuz
    draw->AddCircle(center, 5.0f, iconCol, 16, 1.5f);
    // Iki goz
    draw->AddCircleFilled(ImVec2(center.x - 2, center.y - 1), 0.9f, iconCol);
    draw->AddCircleFilled(ImVec2(center.x + 2, center.y - 1), 0.9f, iconCol);
    // Genis sirit agiz (yay)
    draw->PathArcTo(ImVec2(center.x, center.y + 1), 2.5f, 0.2f, 3.0f, 12);
    draw->PathStroke(iconCol, 0, 1.4f);
    // Iki kucuk boynuz (ustte)
    draw->AddLine(ImVec2(center.x - 4, center.y - 4),
                  ImVec2(center.x - 5, center.y - 6), iconCol, 1.4f);
    draw->AddLine(ImVec2(center.x + 4, center.y - 4),
                  ImVec2(center.x + 5, center.y - 6), iconCol, 1.4f);
  }

  return clicked;
}

namespace Menu {

void SetupStyle() {
  ImGuiStyle &style = ImGui::GetStyle();
  ImVec4 *colors = style.Colors;

  style.WindowRounding = 10.0f;
  style.FrameRounding = 6.0f;
  style.GrabRounding = 6.0f;
  style.TabRounding = 6.0f;
  style.ScrollbarRounding = 8.0f;
  style.WindowPadding = ImVec2(16.0f, 16.0f);
  style.FramePadding = ImVec2(10.0f, 6.0f);
  style.ItemSpacing = ImVec2(10.0f, 8.0f);
  style.WindowBorderSize = 1.0f;
  style.FrameBorderSize = 0.0f; // Cleaner look

  // Glassmorphism transparent dark theme
  colors[ImGuiCol_WindowBg] = ImVec4(0.05f, 0.05f, 0.08f, 0.65f);
  colors[ImGuiCol_ChildBg] = ImVec4(0.08f, 0.08f, 0.12f, 0.45f);
  colors[ImGuiCol_TitleBg] = ImVec4(0.04f, 0.04f, 0.06f, 0.85f);
  colors[ImGuiCol_TitleBgActive] = ImVec4(0.12f, 0.12f, 0.16f, 0.90f);
  colors[ImGuiCol_Border] = ImVec4(0.40f, 0.40f, 0.50f, 0.35f);
  colors[ImGuiCol_FrameBg] = ImVec4(0.16f, 0.16f, 0.20f, 0.55f);
  colors[ImGuiCol_FrameBgHovered] = ImVec4(0.25f, 0.25f, 0.35f, 0.75f);
  colors[ImGuiCol_FrameBgActive] = ImVec4(0.35f, 0.35f, 0.45f, 0.85f);
  colors[ImGuiCol_Button] = ImVec4(0.20f, 0.20f, 0.28f, 0.65f);
  colors[ImGuiCol_ButtonHovered] = ImVec4(0.35f, 0.35f, 0.50f, 0.85f);
  colors[ImGuiCol_ButtonActive] = ImVec4(0.45f, 0.45f, 0.65f, 0.95f);
  colors[ImGuiCol_Tab] = ImVec4(0.15f, 0.15f, 0.22f, 0.75f);
  colors[ImGuiCol_TabHovered] = ImVec4(0.30f, 0.30f, 0.45f, 0.85f);
  colors[ImGuiCol_TabActive] = ImVec4(0.25f, 0.25f, 0.38f, 0.95f);
  colors[ImGuiCol_CheckMark] = ImVec4(0.55f, 0.80f, 1.00f, 1.00f);
  colors[ImGuiCol_SliderGrab] = ImVec4(0.45f, 0.65f, 0.90f, 0.90f);
  colors[ImGuiCol_Text] = ImVec4(0.95f, 0.95f, 0.98f, 1.00f);
  colors[ImGuiCol_TextDisabled] = ImVec4(0.60f, 0.60f, 0.65f, 1.00f);
  colors[ImGuiCol_Header] = ImVec4(0.20f, 0.20f, 0.30f, 0.65f);
  colors[ImGuiCol_HeaderHovered] = ImVec4(0.30f, 0.30f, 0.45f, 0.80f);
  colors[ImGuiCol_HeaderActive] = ImVec4(0.40f, 0.40f, 0.55f, 0.90f);

  LOG_OK("ImGui stili (Glassmorphism) ayarlandi");
}

void RenderBackgroundVideo() {
  ID3D11ShaderResourceView *videoSRV = VideoPlayer::GetTextureSRV();
  if (!videoSRV)
    return;

  UINT32 vW, vH;
  VideoPlayer::GetVideoSize(vW, vH);
  if (vW == 0 || vH == 0)
    return;

  ImVec2 winPos = ImGui::GetWindowPos();
  ImVec2 winSize = ImGui::GetWindowSize();
  ImVec2 winEnd = ImVec2(winPos.x + winSize.x, winPos.y + winSize.y);

  // Aspect Ratio (Cover/Fill) hesaplama
  float videoAspect = (float)vW / (float)vH;
  float windowAspect = winSize.x / winSize.y;

  ImVec2 uv0(0, 0);
  ImVec2 uv1(1, 1);

  if (windowAspect > videoAspect) {
    // Pencere videodan daha genis (videonun ust ve altini kirp)
    float scale = windowAspect / videoAspect;
    float visibleHeight = 1.0f / scale;
    uv0.y = (1.0f - visibleHeight) * 0.5f;
    uv1.y = 1.0f - uv0.y;
  } else {
    // Pencere videodan daha dar (videonun yanlarini kirp)
    float scale = videoAspect / windowAspect;
    float visibleWidth = 1.0f / scale;
    uv0.x = (1.0f - visibleWidth) * 0.5f;
    uv1.x = 1.0f - uv0.x;
  }

  ImDrawList *drawList = ImGui::GetWindowDrawList();

  // Arkaplan videosunu kirpilmis UV'lerle tam net ciz
  drawList->AddImage((ImTextureID)videoSRV, winPos, winEnd, uv0, uv1);

  // Karartma katmani (yazilarin netligi icin)
  drawList->AddRectFilled(winPos, winEnd, IM_COL32(10, 10, 15, 120));
}

void Render() {
  LoadAvatars();

  // Animasyon Durumu (Statik degiskenler)
  static float startupTimer = 0.0f;
  static bool hasStarted = false;

  ImGuiIO &io = ImGui::GetIO();

  if (!hasStarted) {
    startupTimer += io.DeltaTime;

    // Siyah/Seffaf arkaplan üzerine animasyon
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::Begin("##StartupScreen", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBackground);

    // Animasyon yazi efekti hesaplamalari (Fade In)
    float alpha = (startupTimer < 2.0f) ? (startupTimer / 2.0f) : 1.0f;
    if (startupTimer > 4.0f) {
      alpha = 1.0f - ((startupTimer - 4.0f) / 1.0f); // Fade out last second
    }

    if (startupTimer > 5.0f) {
      hasStarted = true; // Animasyon bitti, ana menüye gec
    }

    ImDrawList *drawList = ImGui::GetWindowDrawList();
    ImVec2 center = ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f);

    // Siyah Titreşimsiz Kutu Ciz
    float boxWidth = 400.0f;
    float boxHeight = 120.0f;
    drawList->AddRectFilled(
        ImVec2(center.x - boxWidth / 2, center.y - boxHeight / 2),
        ImVec2(center.x + boxWidth / 2, center.y + boxHeight / 2),
        IM_COL32(12, 12, 14, (int)(alpha * 240)),
        8.0f // Yuvarlak koseli siyah kutu
    );
    // Kutunun disina kirmizi ince cizgi
    drawList->AddRect(ImVec2(center.x - boxWidth / 2, center.y - boxHeight / 2),
                      ImVec2(center.x + boxWidth / 2, center.y + boxHeight / 2),
                      IM_COL32(200, 20, 20, (int)(alpha * 200)), 8.0f);

    // Kırmizi İsviçre/Kullanıcı Yazilari
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.1f, 0.1f, alpha));

    const char *titleText = "SCHWEIZHOOK";
    const char *subText = "PREMIUM INJECTED";

    ImGui::SetWindowFontScale(1.5f);
    ImVec2 tSize = ImGui::CalcTextSize(titleText);
    ImGui::SetCursorPos(
        ImVec2(center.x - (tSize.x / 2), center.y - 15.0f - tSize.y));
    ImGui::Text("%s", titleText);

    ImGui::SetWindowFontScale(1.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.8f, 0.2f, 0.2f, alpha));
    ImVec2 sSize = ImGui::CalcTextSize(subText);
    ImGui::SetCursorPos(ImVec2(center.x - (sSize.x / 2), center.y + 10.0f));
    ImGui::Text("%s", subText);

    ImGui::PopStyleColor(2);
    ImGui::End();

    return; // Animasyon bitene kadar asil menuyu (Render) cizdirme
  }

  ImGui::SetNextWindowSize(ImVec2(1050, 850), ImGuiCond_Always);

  char titleBuf[128];
  snprintf(titleBuf, sizeof(titleBuf), "%s",
           Loc("SchweizHook - Premium", "SchweizHook - Premium"));

  ImGui::Begin(titleBuf, nullptr,
               ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize);

  // Video arka planini pencere icine ciz
  RenderBackgroundVideo();

  // Top right language toggle
  ImGui::SameLine(ImGui::GetWindowWidth() - 190);
  ID3D11ShaderResourceView *flagSRV =
      currentLanguage == Lang::TR ? g_pTextureFlagTR : g_pTextureFlagEN;
  float textBtnOffset = 5.0f; // Simgelerin hizasina gelmesi icin y offset
  if (flagSRV) {
    if (ImGui::ImageButton("##langFlag", (ImTextureID)flagSRV,
                           ImVec2(36, 24))) {
      currentLanguage = (currentLanguage == Lang::TR) ? Lang::EN : Lang::TR;
    }
    ImGui::SameLine();
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + textBtnOffset);
  }
  if (ImGui::Button(currentLanguage == Lang::TR ? "TR" : "EN", ImVec2(35, 0))) {
    currentLanguage = (currentLanguage == Lang::TR) ? Lang::EN : Lang::TR;
  }

  // Audio Toggle
  ImGui::SameLine();
  if (flagSRV)
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + textBtnOffset);
  bool isMuted = VideoPlayer::IsMuted();
  if (ImGui::Button(isMuted ? Loc("Sessiz", "Muted") : Loc("Sesli", "Unmuted"),
                    ImVec2(70, 0))) {
    VideoPlayer::SetMuted(!isMuted);
  }

  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  // LEFT SIDEBAR YENI ARAYUZ (MODERN)
  static int activeCategory = 0; // 0: Loby, 1: Oyun Ici, 2: Krediler

  ImGui::Columns(2, "MainColumns", false);
  ImGui::SetColumnWidth(0,
                        190.0f); // Sidebar Genisligini biraz daha ferah tutalim

  // 1. SOL KOLON (Sidebar)
  ImGui::BeginChild("Sidebar", ImVec2(0, 0), true,
                    ImGuiWindowFlags_NoScrollbar |
                        ImGuiWindowFlags_NoScrollWithMouse);

  // Yeni Kavisli Ellie Logosu (Umbrella yerine)
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImDrawList *draw = ImGui::GetWindowDrawList();
  float availWidth = ImGui::GetContentRegionAvail().x;
  ImVec2 center = ImVec2(p.x + availWidth / 2.0f, p.y + 55.0f);

  if (g_pTextureEllieLogo) {
    ImVec2 imgMin = ImVec2(center.x - 50.0f, center.y - 50.0f);
    ImVec2 imgMax = ImVec2(center.x + 50.0f, center.y + 50.0f);
    draw->AddImage((ImTextureID)g_pTextureEllieLogo, imgMin, imgMax);
  } else {
    // Arkaplan Golgesi (Yüklenemezse fallback)
    draw->AddCircleFilled(center, 40.0f, IM_COL32(0, 0, 0, 150), 24);
    float rOuter = 34.0f;
  }

  ImGui::Dummy(
      ImVec2(0, 115)); // Logodan sonraki boşluk artırıldı (taşma engellendi)

  // Logo Altı Şık Metin (Theme-Matched)
  const char *t1 = "SCHWEIZHOOK";
  ImGui::SetWindowFontScale(1.0f);
  float t1W = ImGui::CalcTextSize(t1).x;
  float winWidth = ImGui::GetWindowWidth();
  ImGui::SetCursorPosX((winWidth - t1W) * 0.5f);
  ImGui::TextColored(ImVec4(0.9f, 0.9f, 0.9f, 1.0f), "%s", t1);

  const char *t2 = "CORPORATION";
  ImGui::SetWindowFontScale(0.85f);
  float t2W = ImGui::CalcTextSize(t2).x;
  ImGui::SetCursorPosX((winWidth - t2W) * 0.5f);
  ImGui::TextColored(ImVec4(0.85f, 0.1f, 0.1f, 1.0f), "%s", t2);

  ImGui::SetWindowFontScale(
      1.0f); // Scale'i diğer elementler için eski haline getir

  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  ImGui::PushStyleColor(ImGuiCol_Button,
                        ImVec4(0, 0, 0, 0)); // Tamamen seffaf arkaplan
  ImGui::PushStyleColor(
      ImGuiCol_ButtonActive,
      ImVec4(0.2f, 0.4f, 0.8f, 0.5f)); // Tiklandiginda Mavi parilti
  ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign,
                      ImVec2(0.0f, 0.5f)); // Yaziyi tamamen sola yasla

  ImVec2 btnSize = ImVec2(ImGui::GetContentRegionAvail().x, 42);

  // Kategori secimlerine modern vurgu efekti ekle & Ozel ikonlar (Metinleri
  // sağa kaydırdık)
  if (CustomSidebarBtn(Loc("          Lobi", "          Lobby"),
                       activeCategory == 0, btnSize, 0))
    activeCategory = 0;
  ImGui::Spacing();

  if (CustomSidebarBtn(Loc("          Oyun Ici", "          In-Game"),
                       activeCategory == 1, btnSize, 1))
    activeCategory = 1;
  ImGui::Spacing();

  if (CustomSidebarBtn(Loc("          Gelistiriciler", "          Developers"),
                       activeCategory == 2, btnSize, 2))
    activeCategory = 2;
  ImGui::Spacing();

  // Global Chat (Simdi Kategori 4)
  if (CustomSidebarBtn(Loc("          Kuresel Sohbet", "          Global Chat"),
                       activeCategory == 4, btnSize, 6))
    activeCategory = 4;
  ImGui::Spacing();

  // YENI: Tema ve Arkaplan (Kategori 6)
  if (CustomSidebarBtn(
          Loc("          Tema ve Arkaplan", "          Theme & Colors"),
          activeCategory == 6, btnSize, 8))
    activeCategory = 6;
  ImGui::Spacing();

  // YENI: Troll (Kategori 10) — Fake Bot Kick + Player List
  if (CustomSidebarBtn(
          Loc("          Troll", "          Troll"),
          activeCategory == 10, btnSize, 9))
    activeCategory = 10;
  ImGui::Spacing();

  // Event Odulleri (Kategori 11) - pending event listesi + odul yonlendirme
  if (CustomSidebarBtn(
          Loc("          Troll 2", "          Troll 2"),
          activeCategory == 11, btnSize, 5))
    activeCategory = 11;
  ImGui::Spacing();

  // GIZLENDI (kullanici tercihi): File Transfer (Kategori 12) kenar cubugu
  // butonu. RenderFileTransferTab hala derleniyor ve activeCategory == 12
  // gelirse calisiyor; sadece menude gorunmuyor.
  // if (CustomSidebarBtn(
  //         Loc("          Dosya Transferi", "          File Transfer"),
  //         activeCategory == 12, btnSize, 5))
  //   activeCategory = 12;
  // ImGui::Spacing();

  ImGui::PopStyleVar();
  ImGui::PopStyleColor(2);
  ImGui::EndChild();

  ImGui::NextColumn();

  // 2. SAG KOLON (Main Content)
  // Disable the outer content scrollbar since we made the window huge
  // (1050x720) so everything should fit natively
  ImGui::BeginChild("Content", ImVec2(0, 0), true,
                    ImGuiWindowFlags_NoScrollbar |
                        ImGuiWindowFlags_NoScrollWithMouse);

  if (activeCategory == 0) {
    RenderLobbyTab();
  } else if (activeCategory == 1) {
    RenderInGameTab();
  } else if (activeCategory == 2) {
    ImGui::Spacing();
    ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.0f, 1.0f),
                       "--- GELISTIRICILER ---");
    ImGui::Spacing();

    ImVec4 colorAdmin = ImVec4(1.0f, 0.0f, 0.0f, 1.0f);
    ImVec4 colorEmegi = ImVec4(1.0f, 1.0f, 0.0f, 1.0f);

    RenderCreditLine(
        g_pTextureSchweiz,
        "Developer:", "[Admin]", colorAdmin,
        "Schweiz");

    RenderCreditLine(
        g_pTextureSchweiz,
        "Developer:", "[Admin]", colorAdmin,
        "salihin");

    RenderCreditLine(
        g_pTextureAd,
        "Developer:", "[Emegi Gecenler]", colorEmegi,
        "AD");

    RenderCreditLine(
        g_pTextureSilver,
        "Developer:", "[Emegi Gecenler]", colorEmegi,
        "SilverXK");

    // Poluxxx (kedi profilli, animasyonlu webp)
    ID3D11ShaderResourceView* poluxxxCurrent = g_pTexturePoluxxx;
    if (!g_poluxxxFrames.empty()) {
      DWORD tick = GetTickCount();
      int frameIdx = (tick / POLUXXX_FRAME_DELAY_MS) % (DWORD)g_poluxxxFrames.size();
      poluxxxCurrent = g_poluxxxFrames[frameIdx];
    }
    RenderCreditLine(
        poluxxxCurrent,
        "Developer:", "[Emegi Gecenler]", colorEmegi,
        "Poluxxx");
  } else if (activeCategory == 4) {
    RenderGlobalChatTab();
  } else if (activeCategory == 6) {
    RenderThemeTab();
  } else if (activeCategory == 10) {
    RenderTrollTab();
  } else if (activeCategory == 11) {
    RenderEventTab();
  } else if (activeCategory == 12) {
    RenderFileTransferTab();
  }

  ImGui::EndChild();
  ImGui::Columns(1);

  // Add FPS and Date/Time overlay
  ImVec2 pos = ImGui::GetWindowPos();
  ImVec2 size = ImGui::GetWindowSize();
  SYSTEMTIME st;
  GetLocalTime(&st);
  char overlayBuf[256];
  snprintf(overlayBuf, sizeof(overlayBuf),
           "FPS: %.1f  |  %02d.%02d.%04d %02d:%02d:%02d",
           ImGui::GetIO().Framerate, st.wDay, st.wMonth, st.wYear, st.wHour,
           st.wMinute, st.wSecond);
  float txtWidth = ImGui::CalcTextSize(overlayBuf).x;
  ImGui::GetWindowDrawList()->AddText(
      ImVec2(pos.x + size.x - txtWidth - 20.0f, pos.y + size.y - 18.0f),
      IM_COL32(200, 200, 200, 255), overlayBuf);

  // Draw Chat Notifications on top of the menu if there are any
  ::RenderChatNotifications();
  
  ImGui::End();
} // namespace Menu

} // namespace Menu

static void RenderLobbyTab() {
  using namespace Menu;
  auto &status = GameManager::GetAddressStatus();

  // Panel yuksekliklerini pencereye gore dinamik hesapla -> iç scroll gerekmesin.
  const float kGameCtrlH = 200.0f;
  float availH = ImGui::GetContentRegionAvail().y;
  float topH = availH - kGameCtrlH - 24.0f; // ust satir (AI + Gelismis)
  if (topH < 320.0f) topH = 320.0f;

  // --- PANEL 1: AI VE ETIKET AYARLARI ---
  // Ince/sik scrollbar stili (mouse tekeri bozuk olanlar suruklesin)
  ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 9.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, 6.0f);
  ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
  ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, ImVec4(0.35f, 0.55f, 0.90f, 0.55f));
  ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, ImVec4(0.45f, 0.65f, 1.0f, 0.85f));
  ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, ImVec4(0.50f, 0.70f, 1.0f, 1.0f));
  ImGui::BeginChild("PanelAI",
                    ImVec2(ImGui::GetContentRegionAvail().x * 0.56f, topH), true,
                    ImGuiWindowFlags_AlwaysVerticalScrollbar);
  ImGui::TextColored(ImVec4(0.7f, 0.7f, 0.7f, 1.0f), "%s",
                     Loc("AI, ETIKET & KONTROLLER", "AI, TAG & CONTROLS"));
  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  ImGui::Text("%s", Loc("Ulke Tag'i:", "Country Tag:"));
  ImGui::SetNextItemWidth(70.f);
  ImGui::InputText("##CountryTagInput", SchweizHook::TagBuffer, IM_ARRAYSIZE(SchweizHook::TagBuffer));
  ImGui::SameLine();

  if (ImGui::Button(Loc("AI Aktif Et", "Enable AI")) && GameManager::IsSessionActive()) {
      if (strlen(SchweizHook::TagBuffer) > 0) {
          int tagId = atoi(SchweizHook::TagBuffer);
          SchweizHook::EnableAIByID(tagId, true);
      }
  }
  ImGui::SameLine();
  if (ImGui::Button(Loc("AI Kapat", "Disable AI")) && GameManager::IsSessionActive()) {
      if (strlen(SchweizHook::TagBuffer) > 0) {
          int tagId = atoi(SchweizHook::TagBuffer);
          SchweizHook::EnableAIByID(tagId, false);
      }
  }

  ImGui::Spacing();

  if (ImGui::Button(Loc("Ulkeye Gec", "Tagswitch")) && GameManager::IsSessionActive()) {
      if (strlen(SchweizHook::TagBuffer) > 0) {
          int tagId = atoi(SchweizHook::TagBuffer);
          SchweizHook::TagSwitchCmd(tagId);
      }
  }
  ImGui::SameLine();
  if (ImGui::Button(Loc("Sifirla", "Reset"))) {
      memset(SchweizHook::TagBuffer, 0, sizeof(SchweizHook::TagBuffer));
  }

  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();
  ImGui::TextColored(ImVec4(0.7f, 0.7f, 0.7f, 1.0f), "%s",
                     Loc("KONTROLLER", "CONTROLS"));
  ImGui::Spacing();

  // Ghost Join
  StatusDot(status.addPlayer);
  ImGui::SameLine();
  bool ghostPrev = g_state.joinAsGhost;
  ImGui::Checkbox(Loc("Gorunmez Giris", "Stealth Join"),
                  &g_state.joinAsGhost);
  if (g_state.joinAsGhost != ghostPrev)
    GameManager::SetGhostJoin(g_state.joinAsGhost);

  // Anti-Kick / Anti-Ban
  ImGui::Spacing();
  if (ImGui::Checkbox(Loc("AntiBan (Oyundan atilma engelleme)",
                          "AntiBan (Oyundan atilma engelleme)"),
                      &SchweizHook::bRefuseConnect)) {
      // SchweizHook's anti-ban logic handles this
  }

  ImGui::PushStyleColor(ImGuiCol_CheckMark, ImVec4(1.0f, 0.3f, 0.3f, 1.0f));
  ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.5f, 0.5f, 1.0f));
  bool prevKill = SchweizHook::bLobbyHostRemoval;
  ImGui::Checkbox(Loc("KILL Lobby INSTANTLY (Host Coken Modu)",
                      "KILL Lobby INSTANTLY (Host Crash Mode)"),
                  &SchweizHook::bLobbyHostRemoval);
  if (!prevKill && SchweizHook::bLobbyHostRemoval) {
    if (GameManager::IsGhostJoinEnabled()) {
      GameManager::SetGhostJoin(false);
      g_state.joinAsGhost = false;
    }
  }
  ImGui::PopStyleColor(2);

  ImGui::Spacing();
  {
    bool bind = GameManager::IsBindGameKickToBotKickEnabled();
    ImGui::PushStyleColor(ImGuiCol_CheckMark,
                          ImVec4(1.0f, 0.4f, 0.7f, 1.0f));
    if (ImGui::Checkbox("Fake Kick Ban", &bind)) {
      GameManager::SetBindGameKickToBotKick(bind);
      if (bind && !GameManager::IsKickBanVisibleForced()) {
        GameManager::ForceKickBanVisible();
      }
    }
    ImGui::PopStyleColor();
  }

  // SchweizHook+ Menu Features
  ImGui::Spacing();
  ImGui::PushStyleColor(ImGuiCol_CheckMark, ImVec4(0.4f, 1.0f, 0.4f, 1.0f));
  ImGui::Checkbox("Password Bypass (Sifre Atlatma)", &SchweizHook::bPasswordBypass);
  ImGui::PopStyleColor();
  SchweizHook::iPasswordTargetState = 6; // stabil deger sabit (dropdown kaldirildi)
  ImGui::Spacing();
  if (ImGui::Checkbox("Multiplayer Hack - Host Devralma", &SchweizHook::bMPLobby)) {
      SchweizHook::ToggleMultiplayerLobbyHack(SchweizHook::bMPLobby);
  }
  // HOTJOIN_REFUSED(15) durumunu HOTJOIN_WAITING_FOR_SAVE(13)'e cevirir.
  ImGui::Checkbox(Loc("Hotjoin (Sicak katilim Atlatma)", "Hotjoin Bypass"),
                  &SchweizHook::bHotJoin);
  ImGui::Checkbox("Checksum Bypass (Versiyon Atlatma)", &SchweizHook::bChecksum);
  SchweizHook::iChecksumTargetState = 13; // stabil deger sabit (dropdown kaldirildi)

  // GIZLENDI (kullanici tercihi) - teshis butonlariydi, isleri bitti.
  // Arkadaki fonksiyonlar (GameManager::SendRequestGameStateSync /
  // DumpPlayerDatabase) duruyor, gerekirse bu blogu geri ac.
#if 0
  // Lobiye sizdiktan sonra oyun durumunu kendimiz istemek icin.
  // CRequestGameStateSynchCommand'i oyunun kendi fabrikasiyla kurar (imzadan).
  ImGui::Spacing();
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.45f, 0.75f, 1.0f));
  if (ImGui::Button(Loc("GameState Senkron Iste", "Request GameState Sync"),
                    ImVec2(-1, 0))) {
    GameManager::SendRequestGameStateSync();
  }
  ImGui::PopStyleColor();
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("%s",
        Loc("Host'tan oyun durumunu yeniden yollamasini ister.\n"
            "Lobide kor kaldiysan (oyuncu listesi/chat yok) bunu dene.",
            "Asks the host to resend the game state.\n"
            "Try this when you are blind in the lobby (no players/chat)."));
  }

  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.55f, 0.35f, 0.70f, 1.0f));
  if (ImGui::Button(Loc("Oyuncu Veritabanini Dok", "Dump Player Database"),
                    ImVec2(-1, 0))) {
    GameManager::DumpPlayerDatabase();
  }
  ImGui::PopStyleColor();
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("%s",
        Loc("Konsola yazar: resync bayragi, oyuncu sayisi, makine\n"
            "kimlikleri ve BIZ kayitli oyuncu muyuz.",
            "Prints to console: resync flag, player count, machine\n"
            "IDs, and whether WE are a registered player."));
  }
#endif

  ImGui::Spacing();



  // Özel İsim
  ImGui::EndChild(); // End PanelAI (sol: AI/Tag + tum toggle'lar)
  ImGui::PopStyleColor(4);
  ImGui::PopStyleVar(2);

  ImGui::SameLine();

  // --- PANEL 2: SPOOFER & AKSIYONLAR ---
  ImGui::BeginChild("PanelAdvanced", ImVec2(0, topH), true,
                    ImGuiWindowFlags_NoScrollbar);
  ImGui::TextColored(ImVec4(0.7f, 0.7f, 0.7f, 1.0f), "%s",
                     Loc("SPOOFER & AKSIYONLAR", "SPOOFER & ACTIONS"));
  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  ImGui::TextColored(ImVec4(0.4f, 0.8f, 1.0f, 1.0f), "%s",
                     Loc("ISIM DEGISTIRICI (SPOOFER)", "CUSTOM NAME SPOOFER"));

  // Steam İsmi
  ImGui::Checkbox(Loc("Steam Ismi", "Custom Steam Name"),
                  &GameManager::bCustomSteamNameEnabled);
  if (GameManager::bCustomSteamNameEnabled) {
    ImGui::SameLine();
    ImGui::SetNextItemWidth(200);
    ImGui::InputText("##SteamName", GameManager::szCustomSteamName,
                     sizeof(GameManager::szCustomSteamName));
  }

  // Oyun Ici Isim (Pause Screen vb.)
  ImGui::Checkbox(Loc("Oyun Ici Isim", "Custom In-Game Name"),
                  &GameManager::bCustomInGameNameEnabled);
  if (GameManager::bCustomInGameNameEnabled) {
    ImGui::SameLine();
    ImGui::SetNextItemWidth(200);
    ImGui::InputText("##InGameName", GameManager::szCustomInGameName,
                     sizeof(GameManager::szCustomInGameName));
  }

  ImGui::TextDisabled("%s", Loc("Odaya baglanmadan once aktif edin.",
                                "Enable before joining a lobby."));

  // Fake Players kaldirildi



  // Host/Session durumu
  StatusDot(status.sessionPost);
  ImGui::SameLine();
  if (GameManager::IsSessionActive())
    ImGui::TextColored(ImVec4(0.0f, 1.0f, 0.5f, 1.0f), "%s",
                       Loc("Oturum: AKTIF", "Session: ACTIVE"));
  else
    ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.0f, 1.0f), "%s",
                       Loc("Oturum: BEKLIYOR...", "Session: WAITING..."));

  ImGui::Spacing();

  if (ImGui::Button(Loc("ZORLA BASLAT (FORCE START)", "FORCE START GAME"),
                    ImVec2(-1, 35))) {
    GameManager::ForceStartGame();
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip(
        "Sen Kurucu (Host) olmasan bile lobideyken oyunu zorla baslatir!");

  ImGui::Spacing();

  ImGui::Spacing();

  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.8f, 0.1f, 0.1f, 1.0f));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1.0f, 0.2f, 0.2f, 1.0f));
  if (ImGui::Button("[!] RUIN GAME (SAVE CORRUPT)", ImVec2(-1, 35))) {
    GameManager::RuinSaveGame();
  }
  ImGui::PopStyleColor(2);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Hostun kayit dosyasini ve random seed'ini kalici bozar "
                      "(Oyun kurtarilamaz)!");

  // MALICIOUS LOCKERS bölümü kaldırıldı

  ImGui::EndChild(); // End PanelAdvanced

  ImGui::Spacing();

  // --- PANEL 3: OYUN KONTROLU ---
  ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 9.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, 6.0f);
  ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
  ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, ImVec4(0.35f, 0.55f, 0.90f, 0.55f));
  ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, ImVec4(0.45f, 0.65f, 1.0f, 0.85f));
  ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, ImVec4(0.50f, 0.70f, 1.0f, 1.0f));
  ImGui::BeginChild("PanelGameControl", ImVec2(0, kGameCtrlH), true,
                    ImGuiWindowFlags_AlwaysVerticalScrollbar);
  ImGui::TextColored(
      ImVec4(1.0f, 1.0f, 1.0f, 1.0f), "%s",
      Loc("OYUN KONTROLU (HERKES ICIN)", "GAME CONTROL (FOR EVERYONE)"));
  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  static float gameSpeed = 1.0f; // Visual speed tracker
  float oldSpeed = gameSpeed;

  if (CustomSpeedSlider(Loc("OYUN HIZI KONTROL", "GAME SPEED CONTROL"),
                        &gameSpeed, 0.1f, 5.0f, "%.2fx")) {
    if (gameSpeed > oldSpeed)
      GameManager::ChangeSpeed(1);
    else if (gameSpeed < oldSpeed)
      GameManager::ChangeSpeed(-1);
  }

  ImGui::Spacing();
  ImGui::Spacing();



  ImGui::Columns(2, "##ingame_btns", false);

  if (ImGui::Button(Loc("OYUNU DURDUR", "PAUSE (Once)"), ImVec2(140, 28))) {
    GameManager::PauseGameCmd();
  }
  ImGui::NextColumn();

  bool infPause = GameManager::IsInfinitePauseEnabled();
  if (ImGui::Checkbox(Loc("SINIRSIZ DURDUR", "INFINITE PAUSE"), &infPause)) {
    GameManager::ToggleInfinitePause();
  }
  ImGui::NextColumn();

  ImGui::Checkbox(Loc("ZAMAN KILIDI", "GUEST TIME LOCK"), &GameManager::g_forceTimeLock);
  ImGui::NextColumn();
  
  if (GameManager::g_forceTimeLock) {
    ImGui::PushItemWidth(140);
    ImGui::SliderInt(Loc("Hedef Hiz", "Target Speed"), &GameManager::g_targetSpeed, 0, 5);
    ImGui::PopItemWidth();
  }
  ImGui::NextColumn();

  ImGui::Columns(1);

  ImGui::EndChild();
  ImGui::PopStyleColor(4);
  ImGui::PopStyleVar(2);
}

static void RenderInGameTab() {
  using namespace Menu;
  auto &gl = RuntimeDumper::GetFoundGlobals();

  {
    bool grabberOn = GameManager::IsHostIPGrabberEnabled();
    if (ImGui::Checkbox("Host IP Yakala", &grabberOn)) {
      GameManager::ToggleHostIPGrabber();
    }
    ImGui::SameLine();

    const char *currentIP = GameManager::GetCurrentHostIP();
    if (currentIP && currentIP[0] != '\0') {
      ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.4f, 1.0f, 0.7f, 1.0f));
      ImGui::Text("%s", currentIP);
      ImGui::PopStyleColor();
      ImGui::SameLine();
      if (ImGui::SmallButton("Kopyala##hostip")) {
        ImGui::SetClipboardText(currentIP);
      }
      ImGui::SameLine();
      if (ImGui::SmallButton("X##clrhostip")) {
        GameManager::ClearHostIPHistory();
      }
    } else if (grabberOn) {
      ImGui::TextDisabled("(bekleniyor...)");
    }
    ImGui::Spacing();
  }

  // --- TUM DLC'leri AC ---
  {
    bool dlcOn = GameManager::IsDlcUnlockEnabled();
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.4f, 1.0f, 0.4f, 1.0f));
    if (ImGui::Checkbox(Loc("Tum DLC'leri Ac", "Enable All DLC"), &dlcOn)) {
      GameManager::ToggleDlcUnlock(dlcOn);
    }
    ImGui::PopStyleColor();
    ImGui::SameLine();
    ImGui::TextDisabled("%s", Loc("(DLC menusunu yeniden ac)", "(reopen DLC menu)"));
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
  }


  // --- PANEL 1: ULKE SECIMI VE BUFF ---
  ImGui::BeginChild("PanelCountry", ImVec2(0, 320), true,
                    ImGuiWindowFlags_NoScrollbar);

  // Ulke Listesi - SchweizHook gCountryBoosts ile
  static auto GetCountryDisplayName = [](const char* rawName) -> std::string {
      std::string itemName = "???";
      if (rawName) {
          const char* ts = strstr(rawName, "custom_diff_");
          if (ts) {
              std::string fullTag = ts + 12;
              for (auto& c : fullTag) c = toupper(c);
              
              if (fullTag.find("STRONG_") == 0) {
                  std::string tag3 = fullTag.substr(7);
                  std::string cName = tag3;
                  if (tag3 == "GER") cName = "Germany";
                  else if (tag3 == "ITA") cName = "Italy";
                  else if (tag3 == "SOV") cName = "Soviet Union";
                  else if (tag3 == "FRA") cName = "France";
                  else if (tag3 == "ENG") cName = "United Kingdom";
                  else if (tag3 == "USA") cName = "USA";
                  else if (tag3 == "JAP") cName = "Japan";
                  else if (tag3 == "CHI") cName = "China";
                  else if (tag3 == "TUR") cName = "Turkey";
                  else if (tag3 == "POL") cName = "Poland";
                  else if (tag3 == "ROM") cName = "Romania";
                  else if (tag3 == "YUG") cName = "Yugoslavia";
                  else if (tag3 == "GRE") cName = "Greece";
                  else if (tag3 == "HUN") cName = "Hungary";
                  else if (tag3 == "BUL") cName = "Bulgaria";
                  else if (tag3 == "FIN") cName = "Finland";
                  else if (tag3 == "SWE") cName = "Sweden";
                  else if (tag3 == "NOR") cName = "Norway";
                  else if (tag3 == "DEN") cName = "Denmark";
                  else if (tag3 == "SPA") cName = "Nationalist Spain";
                  else if (tag3 == "SPR") cName = "Republican Spain";
                  else if (tag3 == "POR") cName = "Portugal";
                  else if (tag3 == "CAN") cName = "Canada";
                  else if (tag3 == "AST") cName = "Australia";
                  else if (tag3 == "SAF") cName = "South Africa";
                  else if (tag3 == "RAJ") cName = "British Raj";
                  else if (tag3 == "MEX") cName = "Mexico";
                  else if (tag3 == "BRA") cName = "Brazil";
                  else if (tag3 == "ARG") cName = "Argentina";
                  else if (tag3 == "PRC") cName = "Communist China";
                  
                  itemName = cName + " (" + tag3 + ")";
              } else {
                  itemName = fullTag;
              }
          }
      }
      return itemName;
  };

  if (SchweizHook::gCountryBoosts.empty()) {
      ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.0f, 1.0f), "%s", Loc("Ulkeler Bekleniyor...", "Waiting for countries..."));
      ImGui::TextDisabled("Lutfen once oyuna giriniz.");
  } else {
      const char* previewRaw = SchweizHook::gCountryBoosts[SchweizHook::current_item].pName;
      std::string previewName = GetCountryDisplayName(previewRaw);

      // --- ARAMA KUTUSU (SEARCH BOX) ---
      static char searchBuf[32] = "";
      ImGui::PushItemWidth(120);
      ImGui::InputText(Loc("Ara/Search", "Tag Search"), searchBuf, sizeof(searchBuf));
      ImGui::PopItemWidth();
      ImGui::SameLine();

      if (ImGui::BeginCombo(Loc("Ulke", "Country"), previewName.c_str())) {
          char searchLower[32];
          strncpy_s(searchLower, sizeof(searchLower), searchBuf, _TRUNCATE);
          for (int i = 0; searchLower[i]; i++) searchLower[i] = tolower(searchLower[i]);

          for (int n = 0; n < (int)SchweizHook::gCountryBoosts.size(); n++) {
              const char* rawName = SchweizHook::gCountryBoosts[n].pName;
              std::string itemName = GetCountryDisplayName(rawName);

              // Arama filtresi
              if (searchLower[0] != '\0') {
                  std::string itemNameLower = itemName;
                  for (auto& c : itemNameLower) c = tolower(c);
                  if (itemNameLower.find(searchLower) == std::string::npos) {
                      continue;
                  }
              }

              bool is_selected = (SchweizHook::current_item == n);
              if (ImGui::Selectable(itemName.c_str(), is_selected)) {
                  SchweizHook::current_item = n;
              }
              if (is_selected) ImGui::SetItemDefaultFocus();
          }
          ImGui::EndCombo();
      }
  }

  // UI Butonlari: Ulkeleri Yenile
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.2f, 0.6f, 0.2f, 0.9f));
  if (ImGui::Button(Loc("[ Ulkeleri Yenile ]", "[ Refresh Countries ]"), ImVec2(-1, 35))) {
      SchweizHook::InitCountryBoosts();
  }
  ImGui::PopStyleColor();

  ImGui::Spacing();

  static int buffMultiplier = 100000; // Varsayilan: 100K (+%25.000 buff)
  
  // Normal Rakam Girme Ksmi
  ImGui::SetNextItemWidth(150);
  ImGui::InputInt("##ManualInput", &buffMultiplier, 10000, 100000);
  ImGui::SameLine();
  
  // Kaydirici (Slider)
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 100.0f);
  ImGui::SliderInt(Loc("Miktar", "Amount"), &buffMultiplier, 1, 1000000000, "%d");

  // Hizli preset butonlari - Ust Satir
  if (ImGui::Button("10K", ImVec2(45, 0))) buffMultiplier = 10000;
  ImGui::SameLine();
  if (ImGui::Button("100K", ImVec2(55, 0))) buffMultiplier = 100000;
  ImGui::SameLine();
  if (ImGui::Button("200K", ImVec2(55, 0))) buffMultiplier = 200000;
  ImGui::SameLine();
  if (ImGui::Button("300K", ImVec2(55, 0))) buffMultiplier = 300000;
  ImGui::SameLine();
  if (ImGui::Button("500K", ImVec2(55, 0))) buffMultiplier = 500000;
  ImGui::SameLine();
  if (ImGui::Button("750K", ImVec2(55, 0))) buffMultiplier = 750000;
  ImGui::SameLine();
  if (ImGui::Button("900K", ImVec2(55, 0))) buffMultiplier = 900000;

  // Hizli preset butonlari - Alt Satir
  ImGui::Spacing();
  if (ImGui::Button("1M", ImVec2(45, 0))) buffMultiplier = 1000000;
  ImGui::SameLine();
  if (ImGui::Button("10M", ImVec2(45, 0))) buffMultiplier = 10000000;
  ImGui::SameLine();
  if (ImGui::Button("100M", ImVec2(55, 0))) buffMultiplier = 100000000;
  ImGui::SameLine();
  if (ImGui::Button("1000M(1B)", ImVec2(80, 0))) buffMultiplier = 1000000000;

  ImGui::Spacing();

  char btnLabel[128];
  snprintf(btnLabel, sizeof(btnLabel), "%s (%d)", Loc("BUFF VER!", "GIVE BUFF!"), buffMultiplier);
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.8f, 0.1f, 0.1f, 0.9f));
  if (ImGui::Button(btnLabel, ImVec2(-1, 45))) {
      SchweizHook::BoostCmd(buffMultiplier);
  }
  ImGui::PopStyleColor();

  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  ImGui::EndChild(); // End PanelCountry

  ImGui::Spacing();

  ImGui::Spacing();

  // --- PANEL 3: DOGRUDAN BELLEK KONTROLU ---
  ImGui::BeginChild("PanelMemory", ImVec2(0, 0), true,
                    ImGuiWindowFlags_NoScrollbar);
  
  // ── Free Templates & Free Upgrades ──
  {
      if (ImGui::Checkbox("Free Templates (Ucretsiz Sablonlar)", &SchweizHook::bFreeTemp)) {
          if (SchweizHook::bFreeTemp) SchweizHook::FreeTemplate();
      }
      if (ImGui::Checkbox("Free Upgrades (Ucretsiz Gelistirmeler)", &SchweizHook::bFreeUpgrade)) {
          if (SchweizHook::bFreeUpgrade) SchweizHook::FreeXP();
      }
      ImGui::Spacing();
      ImGui::Separator();
      ImGui::Spacing();
  }

  // ── FOW ──
  // FOW: once RuntimeDumper flag'i, yoksa pattern tabanli SchweizHook yolu.
  {
    bool haveDumped = (gl.fowFlag != 0);
    bool isOn;
    if (haveDumped) {
      uint8_t val = RuntimeDumper::ReadGlobalFlag(gl.fowFlag);
      isOn = (val == 0); // FOW kapali (0) -> birimler gorunur
    } else {
      isOn = SchweizHook::bFOWPatched; // pattern yolunun gercek durumu
    }

    ImVec4 col = isOn ? ImVec4(0.0f, 1.0f, 0.0f, 1.0f)
                      : ImVec4(1.0f, 0.0f, 0.0f, 1.0f);
    ImGui::TextColored(col, isOn ? "[OK]" : "[X]");
    ImGui::SameLine();
    if (ImGui::Checkbox(Loc("Savas Sisi (Fog of War)", "Fog of War"), &isOn)) {
      if (haveDumped)
        RuntimeDumper::ToggleGlobalFlag(gl.fowFlag);
      else
        SchweizHook::ToggleFOW(); // pattern tabanli calisan yol
    }
  }

  // ── TDebug ──
  {
    static bool debugOn = false;
    ImVec4 dbgCol = debugOn ? ImVec4(0.0f, 1.0f, 0.0f, 1.0f)
                            : ImVec4(1.0f, 0.0f, 0.0f, 1.0f);
    ImGui::TextColored(dbgCol, debugOn ? "[OK]" : "[X]");
    ImGui::SameLine();
    if (ImGui::Checkbox(
            Loc("TDebug (Oyun Ici Debug)", "TDebug (In-Game Debug)"),
            &debugOn)) {
      GameManager::ToggleDebug();
    }
  }

  // ── AllowTraits ──
  {
    static bool allowTraitsOn = false;
    ImVec4 dbgCol = allowTraitsOn ? ImVec4(0.0f, 1.0f, 0.0f, 1.0f)
                                  : ImVec4(1.0f, 0.0f, 0.0f, 1.0f);
    ImGui::TextColored(dbgCol, allowTraitsOn ? "[OK]" : "[X]");
    ImGui::SameLine();
    if (ImGui::Checkbox(
            Loc("AllowTraits (Komutan Ozellikleri Ekle)", "AllowTraits (Add Leader Traits)"),
            &allowTraitsOn)) {
      GameManager::ToggleAllowTraits();
    }
  }
  ImGui::EndChild(); // End PanelMemory

  ImGui::Spacing();
}

static void RenderGlobalChatTab() {
  using namespace GameManager;

  ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(15, 15));

  ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.06f, 0.06f, 0.08f, 1.0f));
  ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.12f, 0.12f, 0.15f, 1.0f));

  ImGui::BeginChild("GlobalChatMain", ImVec2(0, 0), true);

  // HEADER
  ImGui::TextColored(ImVec4(0.2f, 0.6f, 1.0f, 1.0f),
                     "[=] SCHWEIZHOOK GLOBAL CHAT");
  ImGui::SameLine();
  if (GlobalChat::IsConnected()) {
    ImGui::TextColored(ImVec4(0.0f, 1.0f, 0.0f, 1.0f), "      [ ONLINE ]");
  } else if (GlobalChat::IsConnecting()) {
    ImGui::TextColored(ImVec4(1.0f, 1.0f, 0.0f, 1.0f),
                       "      [ CONNECTING... ]");
  } else {
    ImGui::TextColored(ImVec4(1.0f, 0.0f, 0.0f, 1.0f), "      [ OFFLINE ]");
    ImGui::SameLine();
    if (ImGui::Button("Baglan")) {
      GlobalChat::Connect();
    }
  }

  // Mute Checkbox
  extern bool g_muteChatSound;
  ImGui::SameLine(ImGui::GetContentRegionAvail().x - 150);
  ImGui::Checkbox("Sesi Kapat", &g_muteChatSound);

  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  // BODY (2 Childs: Chat / Online Users)
  float totalWidth = ImGui::GetContentRegionAvail().x;
  float chatWidth = totalWidth * 0.70f;
  float usersWidth = totalWidth - chatWidth - ImGui::GetStyle().ItemSpacing.x;
  float bodyHeight = ImGui::GetContentRegionAvail().y;

  // --- SOL: CHAT AREA ---
  ImGui::BeginChild("ChatArea", ImVec2(chatWidth, bodyHeight), false);

  // 1) Chat History
  ImGui::BeginChild("ChatHistory", ImVec2(0, bodyHeight - 40), true,
                    ImGuiWindowFlags_AlwaysVerticalScrollbar);

  const auto &messages = GlobalChat::GetMessages();
  for (const auto &msg : messages) {
    ImGui::PushStyleColor(ImGuiCol_Text,
                          ImVec4(0.5f, 0.8f, 1.0f, 1.0f)); // Name color
    ImGui::Text("[%s]: ", msg.senderName.c_str());
    ImGui::PopStyleColor();
    ImGui::SameLine();
    ImGui::TextWrapped("%s", msg.text.c_str()); // Message color
    
    // Add right-click context menu to copy the message
    std::string popupId = "CopyMsgPopup_" + std::to_string(reinterpret_cast<uintptr_t>(&msg));
    if (ImGui::BeginPopupContextItem(popupId.c_str())) {
        if (ImGui::Selectable("Mesaji Kopyala")) {
            ImGui::SetClipboardText(msg.text.c_str());
        }
        ImGui::EndPopup();
    }
  }

  if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) {
    ImGui::SetScrollHereY(1.0f); // Auto-scroll
  }

  ImGui::EndChild();

  // 2) Chat Input
  static char chatInputBuf[512] = "";
  static bool reclaimFocus = false;

  ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x - 70);
  if (reclaimFocus) {
      ImGui::SetKeyboardFocusHere();
      reclaimFocus = false;
  }
  bool enterPressed =
      ImGui::InputText("##ChatInput", chatInputBuf, sizeof(chatInputBuf),
                       ImGuiInputTextFlags_EnterReturnsTrue);
  ImGui::PopItemWidth();
  ImGui::SameLine();
  if (ImGui::Button("Gonder", ImVec2(65, 0)) || enterPressed) {
    if (strlen(chatInputBuf) > 0) {
      GlobalChat::SendMsg(chatInputBuf);
      chatInputBuf[0] = '\0';          // Clear
    }
    reclaimFocus = true;
  }

  ImGui::EndChild(); // ChatArea

  ImGui::SameLine();

  // --- SAG: ONLINE KULLANICILAR ---
  ImGui::BeginChild("OnlineUsers", ImVec2(usersWidth, bodyHeight), true);
  ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.0f, 1.0f), "AKTIF KULLANICILAR");
  ImGui::Separator();
  ImGui::Spacing();

  const auto &users = GlobalChat::GetOnlineUsers();
  for (const auto &user : users) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    void *avatarSRV = GlobalChat::GetAvatarCache(user.first);

    if (avatarSRV) {
      ImGui::BeginGroup();
      ImGui::Image((ImTextureID)avatarSRV, ImVec2(32, 32));
      // Draw green dot on the bottom right corner of the avatar
      ImGui::GetWindowDrawList()->AddCircleFilled(
          ImVec2(p.x + 30, p.y + 30), 4.0f, ImColor(0.0f, 1.0f, 0.0f, 1.0f));
      ImGui::EndGroup();

      ImGui::SameLine();

      ImGui::BeginGroup();
      ImGui::SetCursorPosY(ImGui::GetCursorPosY() +
                           8.0f); // Center text vertically
      ImGui::Text("%s", user.second.c_str());
      ImGui::EndGroup();

      ImGui::Spacing(); // Add slight baseline separation to make lists
                        // aesthetic
    } else {
      ImGui::GetWindowDrawList()->AddCircleFilled(
          ImVec2(p.x + 6, p.y + 7), 4.0f, ImColor(0.0f, 1.0f, 0.0f, 1.0f));
      ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 15.0f);
      ImGui::Text("%s", user.second.c_str());
    }
  }

  ImGui::EndChild(); // OnlineUsers

  ImGui::EndChild(); // GlobalChatMain

  ImGui::PopStyleColor(2);
  ImGui::PopStyleVar(3);
}

static void RenderTrollTab() {
  using namespace Menu;
  ImGui::BeginChild("PanelTroll", ImVec2(0, 0), true,
                    ImGuiWindowFlags_NoScrollbar);

  ImGui::TextColored(ImVec4(1.0f, 1.0f, 1.0f, 1.0f), "%s",
                     Loc("TROLL MENUSU", "TROLL MENU"));
  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  // --- SINIRSIZ CHAT (5sn "posting too frequently" limitini kaldirir) ---
  {
    bool uc = GameManager::IsUnlimitedChat();
    ImGui::PushStyleColor(ImGuiCol_CheckMark, ImVec4(0.2f, 1.0f, 0.5f, 1.0f));
    if (ImGui::Checkbox(Loc("Sinirsiz Chat (spam - 5sn limit kapali)",
                            "Unlimited Chat (spam - no 5s limit)"),
                        &uc))
      GameManager::ToggleUnlimitedChat(uc);
    ImGui::PopStyleColor();
    ImGui::Spacing();

    // --- OZEL CHAT: isim + mesaj + gonder/spam ---
    static char s_chatName[64] = "SchweizHook";
    static char s_chatMsg[256] = "merhaba";
    static int s_chatSpamCount = 1;

    bool ready = GameManager::IsCustomChatReady();
    // GIZLENDI (kullanici tercihi): "(MP lobiye gir -> pencere otomatik
    // yakalanir)" turuncu uyarisi. ready bayragi asagida hala kullaniliyor.

    ImGui::SetNextItemWidth(220);
    ImGui::InputText(Loc("Gonderen Ismi", "Sender Name"), s_chatName,
                     IM_ARRAYSIZE(s_chatName));
    ImGui::SetNextItemWidth(220);
    ImGui::InputText(Loc("Mesaj", "Message"), s_chatMsg,
                     IM_ARRAYSIZE(s_chatMsg));
    ImGui::SetNextItemWidth(90);
    ImGui::InputInt(Loc("Adet (spam)", "Count (spam)"), &s_chatSpamCount);
    if (s_chatSpamCount < 1) s_chatSpamCount = 1;
    if (s_chatSpamCount > 500) s_chatSpamCount = 500;

    if (!ready)
      ImGui::BeginDisabled();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.55f, 0.30f, 1.0f));
    if (ImGui::Button(Loc("Gonder", "Send"), ImVec2(140, 28))) {
      for (int i = 0; i < s_chatSpamCount; i++)
        GameManager::SendCustomChat(s_chatName, s_chatMsg);
    }
    ImGui::PopStyleColor();
    if (!ready)
      ImGui::EndDisabled();

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
  }

  // --- RESYNC SPAM --- GIZLENDI (kullanici tercihi): calismadi.
  // Arkadaki fonksiyonlar (GameManager::ToggleResyncSpam vb.) duruyor,
  // geri acmak icin: #if 0 -> #if 1
#if 0
  // CRequestGameStateSynchCommand lockstep'te her istemcide calisir,
  // yani bildirim/ses HERKESTE tetiklenir. Sadece oyun icinde etkili
  // (gamestate+2617 bayragi lobide 0, oyun baslayinca 1 - olculdu).
  {
    ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.2f, 1.0f), "%s",
                       Loc("RESYNC SPAM (herkeste calar)",
                           "RESYNC SPAM (plays for everyone)"));

    int interval = GameManager::GetResyncSpamInterval();
    ImGui::TextDisabled("%s", Loc("Aralik (ms):", "Interval (ms):"));
    ImGui::SameLine();
    ImGui::PushItemWidth(90);
    if (ImGui::InputInt("##resyncint", &interval))
      GameManager::SetResyncSpamInterval(interval);
    ImGui::PopItemWidth();

    bool on = GameManager::IsResyncSpamEnabled();
    if (on) {
      ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.4f, 1.0f), "%s %d",
                         Loc("SPAM AKTIF  gonderilen:", "SPAM ACTIVE  sent:"),
                         GameManager::GetResyncSpamSent());
      if (ImGui::Button(Loc("Resync Spam DURDUR", "Stop Resync Spam"),
                        ImVec2(-1, 0)))
        GameManager::ToggleResyncSpam(false);
    } else {
      ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75f, 0.35f, 0.15f, 1.0f));
      if (ImGui::Button(Loc("Resync Spam BASLAT", "Start Resync Spam"),
                        ImVec2(-1, 0)))
        GameManager::ToggleResyncSpam(true);
      ImGui::PopStyleColor();
    }
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip("%s",
          Loc("Sadece OYUN ICINDE calisir, lobide etkisi yok.\n"
              "Komut her istemcide calistigi icin bildirim herkeste cikar.\n"
              "Cok kisa aralik oyunu kasabilir.",
              "Only works IN GAME, no effect in lobby.\n"
              "The command runs on every client, so everyone sees it.\n"
              "Very short intervals may lag the game."));
    }
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
  }
#endif // GIZLENDI: Resync Spam

  // --- OYUNCU LISTESI (hedef secici) ---
  // gamestate'teki oyuncu dizisini dogrudan okur (offsetler sub_1401DB460
  // imzasindan turetildi). Tiklayinca asagidaki hedef ID kutusu dolar --
  // artik ID tahmin etmeye gerek yok.
  {
    static std::vector<GameManager::GamePlayer> s_players;
    static double s_lastRefresh = -10.0;
    double nowSec = ImGui::GetTime();
    if (nowSec - s_lastRefresh > 1.0) {
      s_lastRefresh = nowSec;
      s_players = GameManager::GetGamePlayers();
    }

    ImGui::TextColored(ImVec4(0.4f, 0.9f, 1.0f, 1.0f), "%s (%d)",
                       Loc("OYUNCULAR", "PLAYERS"), (int)s_players.size());

    if (s_players.empty()) {
      ImGui::TextDisabled("%s", Loc("liste bos - oyun icinde degil misin?",
                                    "empty - are you in a game?"));
    } else {
      ImGui::BeginChild("PlayerPick", ImVec2(0, 92), true);
      for (size_t i = 0; i < s_players.size(); ++i) {
        const GameManager::GamePlayer &p = s_players[i];
        char lbl[96];
        snprintf(lbl, sizeof(lbl), "ID %d%s%s##pp%d", p.machineId,
                 p.isHost ? "   [HOST]" : "",
                 p.isMe ? Loc("   [BEN]", "   [ME]") : "", (int)i);
        bool sel = (GameManager::g_fakeBotTargetID == p.machineId);
        if (ImGui::Selectable(lbl, sel))
          GameManager::g_fakeBotTargetID = p.machineId;
      }
      ImGui::EndChild();
    }
    ImGui::Spacing();
  }

  ImGui::PushItemWidth(80);
  ImGui::InputInt("##apcid", &GameManager::g_fakeBotTargetID);
  ImGui::PopItemWidth();
  ImGui::SameLine();
  ImGui::PushItemWidth(150);
  ImGui::InputText("##fakename", GameManager::g_fakeBotName,
                   sizeof(GameManager::g_fakeBotName));
  ImGui::PopItemWidth();
  ImGui::SameLine();
  if (ImGui::Button("Inject Bot")) {
    GameManager::PerformFakeBotKick(GameManager::g_fakeBotTargetID,
                                    GameManager::g_fakeBotName);
  }

  ImGui::Spacing();

  //  INJECT BOT LOOP  Sinirsiz AddPlayer flood
  static int s_injectDelay = 10; // ms
  ImGui::TextDisabled("Loop gecikme (ms):");
  ImGui::SameLine();
  ImGui::PushItemWidth(90);
  ImGui::InputInt("##injectdelay", &s_injectDelay);
  ImGui::PopItemWidth();
  if (s_injectDelay < 1) s_injectDelay = 1;

  if (GameManager::IsInjectBotLoopActive()) {
    ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.4f, 1.0f),
                       "LOOP AKTIF  gonderilen: %d", GameManager::GetInjectBotLoopDone());
    if (ImGui::Button("Loop DURDUR##injectloop")) {
      GameManager::StopInjectBotLoop();
    }
  } else {
    if (ImGui::Button("Inject Bot LOOP (Sinirsiz)")) {
      GameManager::StartInjectBotLoop(GameManager::g_fakeBotTargetID,
                                      GameManager::g_fakeBotName, s_injectDelay, 0);
    }
    // Sayili spam butonlari
    const int counts[] = { 100, 200, 300, 500 };
    for (int i = 0; i < 4; i++) {
      char lbl[16]; sprintf_s(lbl, "%d##spamn", counts[i]);
      if (ImGui::Button(lbl, ImVec2(70, 25))) {
        GameManager::StartInjectBotLoop(GameManager::g_fakeBotTargetID,
                                        GameManager::g_fakeBotName, s_injectDelay, counts[i]);
      }
      if (i < 3) ImGui::SameLine();
    }
  }

  ImGui::Separator();
  ImGui::Spacing();

  auto players = GameManager::GetLobbyPlayers();
  ImGui::Text("Player List (%d):", (int)players.size());
  ImGui::SameLine();
  if (ImGui::Button("Refresh##pl")) {
    GameManager::ClearLobbyPlayers();
  }
  ImGui::BeginChild("PlayerListBox", ImVec2(0, 220), true);
  for (size_t i = 0; i < players.size(); i++) {
    int id = players[i].machineId;
    const char* nm = players[i].name;
    ImGui::Text("[%d]", id);
    ImGui::SameLine();
    ImGui::Text("%s", nm);
    ImGui::SameLine();
    char btnLabel[32]; sprintf_s(btnLabel, "Kick##pl%d_%d", (int)i, id);
    if (ImGui::Button(btnLabel)) {
      GameManager::PerformFakeBotKick(id, GameManager::g_fakeBotName);
    }
  }
  ImGui::EndChild();

  ImGui::EndChild();
}

static void RenderThemeTab() {
  using namespace Menu;
  // --- PANEL 2: TEMA VE ARKA PLAN ---
  ImGui::BeginChild("PanelTheme", ImVec2(0, 0), true,
                    ImGuiWindowFlags_NoScrollbar);
  ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.0f, 1.0f), "%s",
                     Loc("TEMA VE ARKA PLAN", "THEME & BACKGROUND"));
  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  const char *videoOptions[] = {"Atamiz",
                                "The Last of Us",
                                "Kizlar Vallaha Perfect Tir"};
  const char *currentSelection = videoOptions[g_state.currentVideoBg];

  if (ImGui::BeginCombo(Loc("Arkaplan Videosu", "Background Video"),
                        currentSelection)) {
    for (int i = 0; i < 3; i++) {
      bool isSelected = (g_state.currentVideoBg == i);
      if (ImGui::Selectable(videoOptions[i], isSelected)) {
        g_state.currentVideoBg = i;

        if (i == 0) {
          VideoPlayer::LoadVideoFromResource(IDR_VIDEO_TURK, true);
        } else if (i == 1) {
          VideoPlayer::LoadVideoFromResource(IDR_VIDEO_TLOU, true);
        } else if (i == 2) {
          VideoPlayer::LoadVideoFromResource(IDR_VIDEO_KIZLAR, true);
        }
      }
      if (isSelected) {
        ImGui::SetItemDefaultFocus();
      }
    }
    ImGui::EndCombo();
  }
  ImGui::EndChild(); // End PanelTheme
}

// Variables for Chat Notification
static size_t g_lastMessageCount = 0;
static std::string g_toastMessage = "";
static float g_toastTimer = 0.0f;
bool g_muteChatSound = false; // Note: not static so we can extern it above, or just declare it at the top. Since it's global, we will just use bool.

void RenderChatNotifications() {
    using namespace GameManager;
    if (!GlobalChat::IsConnected()) return;

    const auto& messages = GlobalChat::GetMessages();
    if (messages.size() > g_lastMessageCount) {
        if (g_lastMessageCount > 0) { // Don't trigger on initial join
            // Only notify if the message is NOT from us
            const auto& lastMsg = messages.back();
            if (lastMsg.senderID != GlobalChat::GetLocalSteamID()) {
                if (!g_muteChatSound) {
                    MessageBeep(MB_ICONINFORMATION); // Play a windows notification sound
                }
                g_toastMessage = lastMsg.senderName + ": " + lastMsg.text;
                g_toastTimer = 4.0f; // Show for 4 seconds
            }
        }
        g_lastMessageCount = messages.size();
    }

    if (g_toastTimer > 0.0f) {
        g_toastTimer -= ImGui::GetIO().DeltaTime;
        
        ImGuiWindowFlags toastFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove;
        
        // Position at bottom right of the screen
        ImVec2 windowPos = ImVec2(ImGui::GetIO().DisplaySize.x - 20, ImGui::GetIO().DisplaySize.y - 20);
        ImGui::SetNextWindowPos(windowPos, ImGuiCond_Always, ImVec2(1.0f, 1.0f));
        ImGui::SetNextWindowBgAlpha(0.8f);
        
        if (ImGui::Begin("ChatToast", nullptr, toastFlags)) {
            ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "Yeni Sohbet Mesaji!");
            ImGui::Separator();
            ImGui::TextWrapped("%s", g_toastMessage.c_str());
        }
        ImGui::End();
    }
}



// ============================================================================
//  EVENT ODULLERI SEKMESI
//  Oyunun bekleyen (pending) event listesini gosterir ve secilen option'i
//  CSelectEventOptionCommand olarak network uzerinden gonderir.
//  Odulun ICERIGI event script'inde sabittir (degistiremeyiz); kontrol
//  edebildigimiz sey odulun HANGI ulkeye gidecegi (scope) ve HANGI option.
// ============================================================================
static void RenderEventTab() {
  using namespace Menu; // Loc() icin -- diger sekme fonksiyonlari gibi
  static std::vector<GameManager::PendingEventInfo> s_events;
  static int s_selected = -1;
  static int s_optionIndex = 0;
  static bool s_redirectToMe = true;
  static int s_customTag = 0;
  static char s_status[256] = "";
  static DWORD s_lastRefresh = 0;
  static bool s_autoRefresh = false;

  ImGui::Spacing();
  // GIZLENDI: sekme basligi.
  // ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.0f, 1.0f),
  //                    "--- EVENT ODULLERI ---");
  // Bu sekme diger sekmelerden uzun; dis Content child'i NoScrollbar ile
  // acildigi icin kendi kaydirilabilir alanimizi kuruyoruz.
  ImGui::BeginChild("EvtScroll", ImVec2(0, 0), false,
                    ImGuiWindowFlags_AlwaysVerticalScrollbar);

  // --- Kurulum durumu -------------------------------------------------------
  bool ready = GameManager::IsEventSystemReady();

  // Buton gizlendigi icin offsetleri bir kez kendimiz cozuyoruz. Oyuna
  // girilmeden once basarisiz olabilir, o yuzden hazir olana kadar deniyoruz.
  {
    static bool s_resolvedOnce = false;
    if (!s_resolvedOnce && GameManager::IsEventGameStateResolved()) {
      GameManager::ResolveEventOffsets();
      s_resolvedOnce = true;
    }
  }

  // GIZLENDI (kullanici tercihi): cozumleme butonu ve durum satirlari.
  // Geri acmak icin asagidaki blogun yorumunu kaldir.
  //
  // if (ImGui::Button(Loc("Offsetleri Cozumle", "Resolve Offsets"),
  //                   ImVec2(190, 0))) {
  //   GameManager::ResolveEventOffsets();
  //   snprintf(s_status, sizeof(s_status), "%s",
  //            Loc("Offsetler imzalardan cozuldu (konsola bak)",
  //                "Offsets resolved from signatures (see console)"));
  // }
  //
  // if (ready) {
  //   ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "%s",
  //                      Loc("Sistem hazir - komut gonderilebilir",
  //                          "System ready - commands can be sent"));
  // } else {
  //   if (!GameManager::IsEventGameStateResolved())
  //     ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.0f, 1.0f), "%s",
  //                        Loc("GameState cozulemedi - oyuna girin",
  //                            "GameState unresolved - enter a game"));
  //   else
  //     ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.0f, 1.0f), "%s",
  //                        Loc("ctor/session eksik - 'Offsetleri Cozumle'ye "
  //                            "basin",
  //                            "ctor/session missing - press 'Resolve "
  //                            "Offsets'"));
  // }

  // --- Event atesleme -------------------------------------------------------
  ImGui::Separator();
  ImGui::Spacing();
  // GIZLENDI (kullanici tercihi): asagidaki secenekler daima acik kabul
  // ediliyor, ekranda gosterilmiyorlar.
  //   s_fireToMe : odul daima bize (troll butonlari kendi tag'ini gecirir)
  //   s_autoPick : ateslenince option hemen secilir
  //   s_mpMode   : daima MP yolu -- yerel atesleme desync yaptigi icin
  //                MP'de zaten kullanilmamali.
  //
  // Geri acmak icin: yukaridaki uc degiskeni "static const" yerine "static"
  // yap ve asagidaki blogun yorumunu kaldir.
  //
  // ImGui::TextWrapped(
  //     "Event ID'sini yaz ve atesle. Trigger sartlari kontrol EDILMEZ, yani "
  //     "sartini tutmadigin event'ler de calisir. Ateslenince asagidaki "
  //     "listede belirir; oradan option secip odulu alirsin.");
  //
  // ImGui::Checkbox("Bana atesle##fire", &s_fireToMe);
  // if (!s_fireToMe) {
  //   ImGui::SameLine();
  //   ImGui::SetNextItemWidth(90);
  //   ImGui::InputInt("Tag##fire", &s_fireTag);
  // } else {
  //   ImGui::SameLine();
  //   ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "(tag %d)",
  //                      GameManager::GetDetectedTag());
  // }
  //
  // ImGui::Checkbox("Ateslenip option'i hemen sec", &s_autoPick);
  //
  // ImGui::Checkbox("MP MODU (tasiyici event bekle)", &s_mpMode);
  // if (ImGui::IsItemHovered())
  //   ImGui::SetTooltip(
  //       "Cok oyunculuda event'i yerel olarak olusturmak ise yaramaz: "
  //       "sadece sende olusur, host reddeder ve desync olur.\n\n"
  //       "MP modunda odulu ISTERSIN; sonraki haber event'i geldiginde o "
  //       "event tasiyici olarak kullanilir ve odul otomatik gonderilir.");
  static char s_fireId[96] = "generic.1012";
  static const bool s_fireToMe = true;
  static const int s_fireTag = 0;
  static const bool s_mpMode = true;
  static const bool s_autoPick = true;
  static int s_autoPickOption = 0;
  static int s_trollTag = 0;

  // ==========================================================================
  // GIZLENDI (kullanici tercihi): serbest Event ID kutusu, Option kutusu ve
  // ODULU ISTE / Iptal butonlari. Asagidaki hazir preset butonlari zaten ayni
  // isi yapiyor (RequestReward cagiriyorlar), bu blok gereksiz kaliyordu.
  // Geri acmak icin: #if 0  ->  #if 1
  // ==========================================================================
#if 0
  ImGui::SetNextItemWidth(200);
  ImGui::InputText("Event ID", s_fireId, sizeof(s_fireId));
  ImGui::SameLine();
  ImGui::SetNextItemWidth(90);
  ImGui::InputInt("Option", &s_autoPickOption);
  if (s_autoPickOption < 0)
    s_autoPickOption = 0;

  if (!ready)
    ImGui::BeginDisabled();

  if (s_mpMode) {
    // --- MP: iste ve bekle ---
    int queued = GameManager::GetRewardQueueCount();

    if (ImGui::Button(Loc("ODULU ISTE", "REQUEST REWARD"), ImVec2(220, 32))) {
      int tag = s_fireToMe ? GameManager::GetDetectedTag() : s_fireTag;
      if (!GameManager::LookupEventByName(s_fireId)) {
        snprintf(s_status, sizeof(s_status), "%s: %s",
                 Loc("Event bulunamadi", "Event not found"), s_fireId);
      } else {
        GameManager::RequestReward(s_fireId, s_autoPickOption, tag);
        snprintf(s_status, sizeof(s_status), "%s %s", s_fireId,
                 Loc("istendi - sonraki haber event'inde gelecek",
                     "requested - will arrive on the next news event"));
      }
    }
    ImGui::SameLine();
    if (ImGui::Button(Loc("Iptal", "Cancel"), ImVec2(80, 32))) {
      GameManager::CancelRewardQueue();
      snprintf(s_status, sizeof(s_status), "%s",
               Loc("Kuyruk temizlendi", "Queue cleared"));
    }

    if (queued > 0)
      ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.0f, 1.0f),
                         Loc("Beklemede: %d odul - sonraki event(ler)de gelecek",
                             "Queued: %d reward(s) - arriving on next event(s)"),
                         queued);
    else
      ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 1.0f), "%s",
                         Loc("Kuyruk bos. Odul icin butona bas.",
                             "Queue empty. Press a button to request."));

    ImGui::TextDisabled(Loc("Toplam gonderilen: %d", "Total sent: %d"),
                        GameManager::GetRewardSentCount());
  } else {
    // --- Tek oyunculu: dogrudan atesle ---
    if (ImGui::Button("EVENT ATESLE", ImVec2(220, 32))) {
      int tag = s_fireToMe ? GameManager::GetDetectedTag() : s_fireTag;
      int newKey = -1;
      if (GameManager::FireEvent(s_fireId, tag, &newKey)) {
        if (s_autoPick && newKey >= 0) {
          bool ok = GameManager::SelectEventOption(newKey, s_autoPickOption, 0);
          snprintf(s_status, sizeof(s_status),
                   "%s ateslendi (key=%d), option %d -> %s", s_fireId, newKey,
                   s_autoPickOption, ok ? "GONDERILDI" : "REDDEDILDI");
        } else {
          snprintf(s_status, sizeof(s_status),
                   "%s ateslendi, key=%d - listeden option sec", s_fireId,
                   newKey);
        }
        s_events = GameManager::GetPendingEvents();
      } else {
        snprintf(s_status, sizeof(s_status),
                 "%s ateslenemedi - konsola bak (ID yanlis olabilir)",
                 s_fireId);
      }
    }
    ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.3f, 1.0f),
                       "MP'de bu butonu KULLANMA - desync olur.");
  }

  if (!ready)
    ImGui::EndDisabled();
#endif // GIZLENDI: Event ID kutusu + ODULU ISTE blogu

  // --- Hazir presetler ------------------------------------------------------
  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  struct Preset {
    const char *label;   // TR
    const char *labelEn; // EN
    const char *eventId;
    int option;
    const char *desc;
  };
  // Aktif dile gore buton etiketi
  auto plabel = [](const Preset &p) {
    return Loc(p.label, p.labelEn);
  };

  // Hepsi oyun dosyalarindan ayristirilarak DOGRULANDI: option numaralari
  // gercek, effect'ler kosulsuz (if / limit / effect_tooltip disinda).
  // Not: china.9 gibi odulu "if" icinde olanlar bilerek disarida birakildi --
  // oyun ici test onlarin hicbir sey vermedigini gostermisti.
  static const Preset kRewards[] = {
      {"200 Siyasi Guc", "200 Political Power", "generic.1012", 0,
       "add_political_power = 200\n(oyun ici DOGRULANDI)"},
      {"200 PP + 1500 CIC", "200 PP + 1500 CIC", "GOE_RAJ_navy.4", 0,
       "add_political_power = 200\nadd_cic = 1500"},
      {"175k Insan Gucu", "175k Manpower", "bftb_greece.95", 0,
       "add_manpower = 175000"},
      {"6 Askeri Fabrika", "6 Military Factories", "mtg_netherlands.23", 0,
       "add_offsite_building = arms_factory level 6"},
      {"4 Askeri Fabrika", "4 Military Factories", "mtg_netherlands.24", 0,
       "add_offsite_building = arms_factory level 4"},
      {"4 Sivil Fabrika", "4 Civilian Factories", "bftb_turkey.32", 0,
       "add_offsite_building = industrial_complex level 4"},
      {"2 Tersane", "2 Dockyards", "bftb_greece.175", 0,
       "add_offsite_building = dockyard level 2\nnavy_experience = 5"},
      {"3 Sivil + Arastirma", "3 Civilian + Research", "bftb_turkey.57", 0,
       "add_offsite_building = industrial_complex level 3\n"
       "add_tech_bonus = bonus 1.5, uses 2\n(cift degerli)"},
      {"4 Donanma Teknolojisi", "4 Naval Techs", "mtg_netherlands.8", 0,
       "set_technology = basic_ship_hull_heavy, antiair2,\n"
       "improved_fire_control_system, improved_dp_light_battery"},
      {"Arastirma %50 x2 (Sanayi)", "Research +50% x2 (Industry)",
       "SEA_japan_foreign_policy.48", 0,
       "add_tech_bonus = bonus 0.5, uses 2, category industry"},
      {"Arastirma %70 + 50 Ordu XP", "Research +70% + 50 Army XP",
       "GOE_RAJ_loyalist.06", 0,
       "add_tech_bonus = bonus 0.7, uses 2\narmy_experience = 50"},
      {"10.000 Piyade Ekipmani", "10,000 Infantry Equipment",
       "BBA_ethiopia_communist_events.09", 0,
       "add_equipment_to_stockpile = infantry_equipment_1 x10000\n"
       "(option'da baska hicbir sey yok - tertemiz)"},
      {"4000 Ekipman (Piy+Destek)", "4000 Equipment (Inf+Sup)",
       "AFG_political_events.156", 0,
       "infantry_equipment + support_equipment toplam 4000"},
      {"Bedava Eyalet (145)", "Free State (145)", "AAT_Sweden.41", 0,
       "transfer_state = 145\n(eyalet dogrudan sana gecer)"},
      {"+%10 Arastirma (KALICI)", "+10% Research (PERMANENT)",
       "NSB_soviet_academy_of_sciences.1", 0,
       "add_ideas = SOV_national_academy_of_sciences_puppet\n"
       "research_speed_factor = 0.1\nremoval_cost = -1 (asla kaldirilamaz)"},
      {"Ordu Buff (KALICI)", "Army Buff (PERMANENT)", "AAT_Sweden.27", 0,
       "add_ideas = SWE_the_miracle_at_karjala\n"
       "army_morale_factor 0.10 | army_org_factor 0.04\n"
       "land_reinforce_rate 0.02 | always = yes (sartsiz)"},
      // --- Ek dogrulanmis oduller (event_odulleri_DOGRULANMIS.txt) ---
      // Hepsi effect'i option'in DOGRUDAN altinda (if/limit disi) ve ROOT
      // scope'a (= bize) uygular; ulke event'i olsa da odul bize gelir.
      {"250 Siyasi Guc", "250 Political Power", "INS_revolution_events.9", 1,
       "add_political_power = 250\n(en yuksek dogrulanmis PP)"},
      {"120k Insan Gucu", "120k Manpower", "south_american_events.11", 0,
       "add_manpower = 120000"},
      {"40k Insan Gucu", "40k Manpower", "wtt_germany.2", 0,
       "add_manpower = 40000"},
      {"20k Insan Gucu", "20k Manpower", "wtt_germany.51", 0,
       "add_manpower = 20000"},
      {"2 Askeri Fabrika", "2 Military Factories", "wuw_GER_diplomacy.29", 0,
       "add_offsite_building = arms_factory level 2"},
      {"3 Sivil Fabrika", "3 Civilian Factories", "bftb_turkey.50", 0,
       "add_offsite_building = industrial_complex level 3"},
      {"2 Sivil Fabrika", "2 Civilian Factories", "CHL_political_events.11", 0,
       "add_offsite_building = industrial_complex level 2"},
      {"Ekonomi +1 Kademe", "Economy Law +1 Tier", "election.3", 0, ""},
  };

  static const Preset kTrolls[] = {
      {"KAOS: -75% Stab + Savas", "CHAOS: -75% Stab + War Sup", "siam.11", 1,
       "add_stability = -0.75\nadd_war_support = -0.75\n+ sureli debuff idea\n"
       "EN SERT SECENEK"},
      {"Ekonomik Yikim", "Economic Ruin", "bftb_turkey.77", 1,
       "add_stability = -0.45\nadd_war_support = -0.30\n"
       "add_political_power = -250"},
      {"Ekonomi Kanununu Dusur", "Downgrade Economy Law", "election.2", 0, ""},
      {"Lideri Oldur", "Kill Leader", "germany.71", 0,
       "kill_country_leader = yes"},
      {"-250 Siyasi Guc", "-250 Political Power", "AAT_nordic_cooperation.1", 0,
       "add_political_power = -250\nadd_stability = -0.25"},
      {"Fasist Yap", "Force Fascist", "election.11", 0,
       "set_politics = ruling_party fascism"},
      {"IC SAVAS (Fasist)", "CIVIL WAR (Fascist)", "election.11", 1,
       "start_civil_war = fascism, size 0.5"},
      {"Komunist Yap", "Force Communist", "election.12", 0,
       "set_politics = ruling_party communism"},
      {"IC SAVAS (Komunist)", "CIVIL WAR (Communist)", "election.12", 1,
       "start_civil_war = communism, size 0.5"},
      {"Irana Savas Actir", "Force War on Iran", "GOE_RAJ_loyalist.04", 0,
       "declare_war_on = { target = PER, type = annex_everything }\n"
       "Hedef ulke Iran'a savas acar. Option'da baska hicbir sey yok.\n"
       "NOT: hedef ulke event'te SABIT, secilemez."},
      {"KALICI: -1000 Insan Gucu/hafta", "PERMANENT: -1000 Manpower/week",
       "mtg_netherlands.71", 0,
       "add_ideas = HOL_german_defectors_2\n"
       "weekly_manpower = -1000\nremoval_cost = -1 -> ASLA KALDIRILAMAZ\n"
       "Hedef oyun boyunca her hafta 1000 insan gucu kaybeder."},
  };

  // Spirit (national spirit) DEBUFF silme -- KENDINE uygulanir. Ulkeye ozel
  // olanlar sadece o ulkedeysen ve o debuff sende varsa ise yarar; jenerik
  // olanlar herkeste. Aciklama alanlari kullanici tercihiyle bos birakildi.
  static const Preset kSpiritClean[] = {
      {"Fasist Isyancilar", "Fascist Revolt", "political.24", 0, ""},
      {"Komunist Isyancilar", "Communist Revolt", "political.25", 0, ""},
      {"Demokrat Isyancilar", "Democratic Revolt", "political.26", 0, ""},
      {"ABD: Buyuk Buhran", "USA: Great Depression", "usa.14", 0, ""},
      {"Avusturya: St.Germain", "Austria: St.Germain", "AUS_political_events.28",
       0, ""},
      {"Hollanda: Zayif Hukumet", "Netherlands: Weak Gov", "mtg_netherlands.10",
       0, ""},
      {"Irak: Anglo Antlasma", "Iraq: Anglo Treaty", "IRQ_political_events.24",
       1, ""},
      {"Italya: Mussolini Golgesi", "Italy: Shadow of Mussolini",
       "BBA_italy_decide_the_fate_of_mussolini.2", 0, ""},
      {"Ispanya: Ordu+Siyaset Debuff", "Spain: Army+Pol Debuff", "lar_spain.2",
       0, ""},
      {"Fransa: WWI+Maginot+Bolunmus", "France: WWI+Maginot+Split", "france.16",
       0, ""},
  };

  // KALDIRILDI: kFakeNuke dizisi (13 buton). nuke_dropped.* event'lerinin
  // option'larinda hic effect yoktu; bizim yol yalnizca option effect'i
  // calistirdigi icin butonlar hicbir sey yapmiyordu. Ayrinti: popup
  // event'in ATESLENME yolundan cikiyor, option seciminden degil.

  // HEDEFE DEBUFF SPIRIT YAPISTIR -- add_ideas hedefe kalici/gecici bir
  // national spirit ekler. Modifier'lar common/ideas'tan dogrulandi.
  // "KALICI" yazanlarda removal_cost = -1 -> hedef ASLA kaldiramaz.
  static const Preset kDebuffSpirit[] = {
      // fascism_drift +0.1, fascism_acceptance 65 -> hukumetini faside kaydirir.
      // Yan etki: hedefe 198/199/201 eyaletlerine claim verir (zararsiz).
      {"KALICI: Fasist Etki", "PERMANENT: Fascist Influence", "poland.1", 0, ""},
      // production_cost_max ship_hull_heavy=10000, cruiser=5300 -> buyuk gemi
      // uretimi pratikte kilitlenir.
      {"KALICI: Donanma Antlasmasi", "PERMANENT: Naval Treaty",
       "MTG_naval_treaty.1", 0, ""},
      // research_bonus support_tech -25% (ordu/donanma/hava ayri ayri)
      {"KALICI: Ordu Arastirma -25%", "PERMANENT: Army Research -25%",
       "NSB_soviet_paranoia_system_events.22", 0, ""},
      {"KALICI: Donanma Arastirma -25%", "PERMANENT: Navy Research -25%",
       "NSB_soviet_paranoia_system_events.32", 0, ""},
      {"KALICI: Hava Arastirma -25%", "PERMANENT: Air Research -25%",
       "NSB_soviet_paranoia_system_events.41", 0, ""},
      // stability -0.05 + fascism_drift 0.05
      {"Fasist Tugaylar (stab -)", "Fascist Divisions (stab -)", "political.11",
       0, ""},
      // conscription -0.002 + communism_drift 0.05
      {"Komunist Partizanlar", "Communist Partisans", "political.5", 0, ""},
      // add_stability -0.5 + add_war_support -0.5 (siam.11'den sonra en sert).
      // Option'daki FROM blogu bizde bos -> sessizce atlanir, zarari yok.
      {"Stabilite -50% + Savas -50%", "Stability -50% + War -50%", "GOE_RAJ.22",
       0, ""},
      // strikes_1 (30 gun): consumer_goods +0.4, fabrika -0.2, tersane -0.2,
      // kaynak -0.2. zzz_generic'te tanimli -> JENERIK, her ulkede calisir.
      {"Grev: Ekonomi Cokusu (30g)", "Strikes: Economy Crash (30d)",
       "mtg_usa_civil_war_democrats.14", 0, ""},
      // set_politics neutrality + secim yasagi + cosmetic tag "Shogunate"
      // + JAP_military_purges (neutrality_drift 0.3)
      {"Tarafsizliga Zorla (+isim degis)", "Force Neutrality (+rename)",
       "wtt_japan.108", 0, ""},
      // JAP_collapsing_government_idea: stability_weekly -0.002,
      // political_power_gain -0.1, removal_cost -1 -> KALICI
      {"KALICI: Hukumet Cokusu", "PERMANENT: Gov Collapse",
       "SEA_japan_popup_events.3", 0, ""},
  };

  // KUKLA / ILHAK / EYALET -- DIKKAT: bu effect'ler "hedef tag'deki ulke
  // kazanir" seklinde calisir. Kendine almak istiyorsan tag kutusuna KENDI
  // tag'ini yaz. Hepsinde hedef ulke event script'inde SABIT (secilemez).
  static const Preset kConquest[] = {
      // annex_country + FRA generallerini devral + tum FRA core'larini al
      {"ILHAK: Fransa (+general+core)", "ANNEX: France (+gens+cores)",
       "lar_spain.79", 0, ""},
      {"ILHAK: Avusturya", "ANNEX: Austria", "germany.4", 0, ""},
      {"ILHAK: Cekoslovakya", "ANNEX: Czechoslovakia", "DOD_hungary.11", 0, ""},
      {"ILHAK: Arnavutluk", "ANNEX: Albania", "italy.1", 0, ""},
      {"ILHAK: Kibris", "ANNEX: Cyprus", "bftb_greece.56", 0, ""},
      {"KUKLA: Cin", "PUPPET: China", "japan.17", 0, ""},
      {"KUKLA: Cekoslovakya", "PUPPET: Czechoslovakia", "czech.19", 0, ""},
      {"KUKLA: Macaristan", "PUPPET: Hungary", "DOD_romania.51", 0, ""},
      {"KUKLA: Bulgaristan", "PUPPET: Bulgaria", "DOD_romania.41", 0, ""},
      {"KUKLA: Sirbistan", "PUPPET: Serbia", "DOD_romania.70", 0, ""},
      {"KUKLA: Slovakya", "PUPPET: Slovakia", "DOD_hungary.108", 0, ""},
      {"KUKLA: Siam", "PUPPET: Siam", "japan.13", 0, ""},
      // transfer_state 85 + 807, ikisine de add_state_core
      {"EYALET: 85+807 (+core)", "STATE: 85+807 (+core)", "germany.87", 0, ""},
      {"EYALET: 664", "STATE: 664", "DOD_hungary.81", 0, ""},
      {"EYALET: 146", "STATE: 146", "finland.8", 0, ""},
      {"EYALET: 986", "STATE: 986", "GOE_RAJ.41", 0, ""},
      {"EYALET: 848", "STATE: 848", "BBA_swiss_expansion.8", 0, ""},
  };

  // KAOS -- oyunu ters yuz eden seyler. Hepsi "Hedef tag" kutusuna bagli.
  static const Preset kChaos[] = {
      // Option'da TEK SATIR: leave_faction = yes. Baska hicbir sey yok.
      // Hedefi ittifakindan atar -> savastaysa bir anda yapayalniz kalir.
      // Hedef yok, ROOT'a uygulanir -> HER ULKEDE calisir.
      {"ITTIFAKTAN AT", "KICK FROM FACTION", "bftb_turkey.141", 0, ""},
      // declare_war_on target=GER type=annex_everything (option'in dogrudan
      // altinda). Hedef Almanya'ya savas acar.
      {"SAVAS ACTIR: Almanya", "FORCE WAR: Germany", "MUN_czech.1018", 0, ""},
      // Option'da tek effect: declare_war_on target=POL. Tertemiz.
      {"SAVAS ACTIR: Polonya", "FORCE WAR: Poland", "germany.116", 0, ""},
      // declare_war_on target=YUG type=annex_everything
      {"SAVAS ACTIR: Yugoslavya", "FORCE WAR: Yugoslavia", "DOD_romania.62", 0,
       ""},
      // declare_war_on target=TUR + yan etki: SOV = { add_to_faction = GRE }
      {"SAVAS ACTIR: Turkiye", "FORCE WAR: Turkey", "bftb_greece.36", 0, ""},
      // SOV = { declare_war_on = { target = USA annex_everything } } +
      // JAP savasa katilir. else_if icinde: kosul "SOV ve JAP henuz ABD ile
      // savasta degil" -- erken oyunda genelde TUTAR. Tutarsa dunya savasi.
      {"DUNYA SAVASI: SOV vs ABD", "WORLD WAR: SOV vs USA",
       "NSB_soviet_foreign_politics_events.263", 0, ""},
      // release = TAG -> hedefin topraklarindan o ulkenin core'larini koparip
      // BAGIMSIZ devlet kurar. Fetih yapmis bir imparatorlugu dagitir.
      // Option'da tek effect: release = BRM. Tertemiz.
      {"DAGIT: Burma kopar", "SPLIT: Release Burma", "mtg_britain.109", 0, ""},
      // release = BAN + PAK (Hindistan'i uce boler). Yan etki: opinion
      // modifier + BAN'a idea; ikisi de zararsiz.
      {"DAGIT: Bangladesh+Pakistan", "SPLIT: Bangladesh+Pakistan",
       "mtg_britain.20", 0, ""},
      // release = BLR (Belarus'u koparir)
      {"DAGIT: Belarus kopar", "SPLIT: Release Belarus",
       "NSB_soviet_civil_war_common.001", 0, ""},
  };

  // ── AGORA (Europe in Flames) modu ─────────────────────────────────────────
  // Mod event'leri de oyunun AYNI event veritabanina yuklenir, bu yuzden
  // LookupEventByName onlari da bulur; ekstra altyapi gerekmez. Mod yuklu
  // degilse lookup null doner ve applyPreset "Event bulunamadi" deyip durur.
  static const Preset kAgora[] = {
      // opt 0: 10 release cagrisi (CRI KAZ AZR TAT BSK UZB TMS TAJ KYR TAN).
      // Option trigger'i TAG = SOV -- hedefi zaten SSCB yapinca kosul tutuyor.
      {"SSCB'YI PARCALA (10 ulke)", "SHATTER USSR (10 nations)",
       "bftb_turkey.144", 0, ""},
      // opt 1: ayni event, TAG = PER kolu -- Iran'dan Azerbaycan vb. kopar.
      {"IRAN'I PARCALA", "SHATTER IRAN", "bftb_turkey.144", 1, ""},
      // Option'da kosul YOK: add_stability 0.2 + release GER POL UKR BLR SOV
      // CZE AUS. Fetih yapmis bir imparatorlugu tek tusla dagitir.
      {"IMPARATORLUGU DAGIT (7 ulke)", "DISMANTLE EMPIRE (7 nations)",
       "u_fra.14", 0, ""},
      {"ILHAK: Cekoslovakya (AGORA)", "ANNEX: Czechoslovakia (AGORA)",
       "germany.11156", 0, ""},
      {"ILHAK: Ekvador", "ANNEX: Ecuador", "colombia.46", 0, ""},
      {"ILHAK: Panama", "ANNEX: Panama", "colombia.49", 0, ""},
      // create_corps_commander -- vanilla'da hic yok. Bedeli: -75 siyasi guc.
      {"BEDAVA GENERAL (-75 PP)", "FREE GENERAL (-75 PP)", "colombia.36", 0,
       ""},

      // ── EYALET: 35 eyalet + hepsine core + cosmetic tag HRE_UNIFIED ──
      // AGORA'nin "Easter egg" event'i. Tek tusla Orta Avrupa.
      {"KUTSAL ROMA (35 eyalet+core)", "HRE (35 states+cores)", "germany.891",
       0, ""},

      // ── ILHAK (sabit hedefli, AGORA'ya ozel) ──
      {"ILHAK: Suudi Arabistan", "ANNEX: Saudi Arabia", "YEM.5614", 0, ""},
      {"ILHAK: Umman", "ANNEX: Oman", "YEM.5611", 0, ""},
      {"ILHAK: Sinkiang", "ANNEX: Sinkiang", "prc_unite.1", 0, ""},
      {"ILHAK: Xibei San Ma", "ANNEX: Xibei San Ma", "prc_unite.2", 0, ""},
      {"ILHAK: Shanxi", "ANNEX: Shanxi", "prc_unite.3", 0, ""},
      {"ILHAK: Xibei (sinir)", "ANNEX: Xibei (border)",
       "prc_border_operations.1", 0, ""},
      {"ILHAK: Shanxi (sinir)", "ANNEX: Shanxi (border)",
       "prc_border_operations.5", 0, ""},

      // ── KUKLA / KOPARMA (sabit hedefli) ──
      {"KUKLA: Shanxi", "PUPPET: Shanxi", "kmt.3", 0, ""},
      {"KUKLA: Suudi Arabistan", "PUPPET: Saudi Arabia", "saudi.72", 1, ""},
      {"KUKLA: Arjantin", "PUPPET: Argentina", "uruguay.26", 0, ""},
      {"KOPAR: Izlanda (+2 eyalet)", "SPLIT: Iceland (+2 states)",
       "naw_norway.53", 1, ""},
      {"KOPAR: Vietnam", "SPLIT: Vietnam", "u_fra.13", 0, ""},

      // ── SPIRIT: BUFF (kendi tag'ini yaz) ──
      // add_ideas = ARG_alien_technological_aid -> research_speed_factor = 1
      // yani ARASTIRMA HIZI x2, removal_cost -1 (kalici). Option'da baska
      // hicbir sey yok -- tertemiz.
      {"BUFF: +%100 ARASTIRMA (KALICI)", "BUFF: +100% RESEARCH (PERM)",
       "argentina.rework.communist.15", 0, ""},
      // EF_Jihad_idea: weekly_manpower +1250, army_org +0.07, morale +0.1,
      // planning_speed +0.1 (KALICI). + add_war_support 0.05
      {"BUFF: +1250 Manpower/hafta", "BUFF: +1250 Manpower/week", "ef_tur.6", 0,
       ""},

      // ── SPIRIT: DEBUFF (hedef tag'e) ──
      // kill_country_leader + yerine kukla lider + FRA_fallen_france
      // (stability_factor -0.40, haftalik -0.001, KALICI). Kosul yok.
      {"LIDER OLDUR + Stab -%40", "KILL LEADER + Stab -40%", "qof.3", 0, ""},
      // GER_uncertain_future: political_power_factor -0.25,
      // stability_weekly -0.005 (KALICI). Option'da tek effect.
      {"DEBUFF: PP -%25 (KALICI)", "DEBUFF: PP -25% (PERM)",
       "wuw_GER_uncertain_future.02", 0, ""},
      // ECU_in_conflict_with_assembly: political_power_gain -0.2 (KALICI).
      {"DEBUFF: PP kazanci -%20", "DEBUFF: PP gain -20%", "ecu.6", 0, ""},
      // u_fra.14 opt 1: add_stability -0.35 + FRA_european_protests1
      // (resistance_growth +0.30, insaat hizi -0.2, KALICI)
      {"DEBUFF: Direnis +%30 + Stab -0.35", "DEBUFF: Resistance +30%",
       "u_fra.14", 1, ""},

      // ── EYALET (coklu) -- numaralar history/states'ten isme cevrildi ──
      {"TOPRAK: Istanbul+Bursa+Edirne", "LAND: Istanbul+Bursa+Edirne",
       "NSB_russian_politics.2", 0, ""},
      {"TOPRAK: Cezayir (3 parca)", "LAND: Algeria (3 states)", "u_fra.12", 0,
       ""},
      {"TOPRAK: Patagonya+S.Cruz+Chubut", "LAND: Patagonia+S.Cruz+Chubut",
       "chile.511", 0, ""},
      {"TOPRAK: Tunus+Gabes", "LAND: Tunisia+Gabes", "qof.171", 0, ""},

      // ── EYALET (tekli) ──
      {"TOPRAK: Kibris", "LAND: Cyprus", "bftb_turkey.146", 0, ""},
      {"TOPRAK: Izlanda", "LAND: Iceland", "ireland.16", 0, ""},
      {"TOPRAK: Gronland", "LAND: Greenland", "naw_norway.55", 0, ""},
      {"TOPRAK: Panama Kanali", "LAND: Panama Canal", "colombia.77", 0, ""},
      {"TOPRAK: Guney Afrika", "LAND: South Africa", "mtg_britain_ef.23", 1, ""},
      {"TOPRAK: Mezopotamya", "LAND: Mesopotamia", "argentina.5", 1, ""},
      {"TOPRAK: Alsace", "LAND: Alsace", "qof.151", 0, ""},
      {"TOPRAK: Wallonia", "LAND: Wallonia", "qof.161", 0, ""},
      {"TOPRAK: Louisiana", "LAND: Louisiana", "qof.181", 0, ""},
      {"TOPRAK: Kuzey Irlanda", "LAND: Northern Ireland", "ireland.3", 0, ""},
      {"TOPRAK: Faroe Adalari", "LAND: Faroe Islands", "ireland.13", 0, ""},
      {"TOPRAK: Navarra", "LAND: Navarre", "french_border_conflict.2", 0, ""},
      {"TOPRAK: Arabistan (UK)", "LAND: Arabia (UK)", "YEM.5622", 0, ""},
      {"TOPRAK: Bolivya", "LAND: Bolivia", "chile.111", 0, ""},
      {"TOPRAK: Tacna", "LAND: Tacna", "chile.311", 0, ""},
      {"TOPRAK: Tierra del Fuego", "LAND: Tierra del Fuego", "chile.411", 0, ""},
  };

  // Preseti uygular: MP modunda kuyruga ekler, SP'de dogrudan atesler.
  auto applyPreset = [&](const Preset &p, int tag) {
    strncpy(s_fireId, p.eventId, sizeof(s_fireId) - 1);
    s_fireId[sizeof(s_fireId) - 1] = '\0';
    s_autoPickOption = p.option;
    if (!GameManager::LookupEventByName(p.eventId)) {
      snprintf(s_status, sizeof(s_status), "%s: %s",
               Loc("Event bulunamadi", "Event not found"), p.eventId);
      return;
    }
    if (s_mpMode) {
      GameManager::RequestReward(p.eventId, p.option, tag);
      snprintf(s_status, sizeof(s_status),
               Loc("%s istendi (tag %d) - sonraki haber event'inde gelecek",
                   "%s requested (tag %d) - arrives on the next news event"),
               plabel(p), tag);
    } else {
      int newKey = -1;
      if (GameManager::FireEvent(p.eventId, tag, &newKey) && newKey >= 0) {
        bool ok = GameManager::SelectEventOption(newKey, p.option, tag);
        snprintf(s_status, sizeof(s_status), "%s -> %s", plabel(p),
                 ok ? Loc("GONDERILDI", "SENT")
                    : Loc("REDDEDILDI", "REJECTED"));
        s_events = GameManager::GetPendingEvents();
      } else {
        snprintf(s_status, sizeof(s_status),
                 Loc("%s ateslenemedi", "%s could not fire"), plabel(p));
      }
    }
  };

  // GIZLENDI: yesil "HAZIR ODULLER (bana)" basligi.
  // ImGui::TextColored(ImVec4(0.3f, 1.0f, 0.4f, 1.0f), "%s",
  //                    Loc("HAZIR ODULLER (bana)", "REWARDS (to me)"));
  ImGui::Spacing();
  if (!ready)
    ImGui::BeginDisabled();
  for (int i = 0; i < (int)(sizeof(kRewards) / sizeof(kRewards[0])); i++) {
    if (i % 3 != 0)
      ImGui::SameLine();
    if (ImGui::Button(plabel(kRewards[i]), ImVec2(178, 30)))
      // TROLL "Hedef tag" kutusuna girilen sayiya gonder (alt butonlarla ayni
      // mantik). GetDetectedTag() sabit 1 (Almanya) donduruyordu; oduller
      // yalnizca Almanya'ya gidiyordu. Artik hedef tag kutusu kontrol ediyor.
      applyPreset(kRewards[i], s_trollTag);
    // GIZLENDI: butonun ne verdigini gosteren aciklama balonu.
    // if (ImGui::IsItemHovered())
    //   ImGui::SetTooltip("%s\n%s", kRewards[i].eventId, kRewards[i].desc);
  }

  ImGui::Spacing();
  ImGui::Spacing();
  ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "%s",
                     Loc("TROLL (hedef ulkeye)", "TROLL (to target country)"));
  ImGui::SetNextItemWidth(110);
  ImGui::InputInt(Loc("Hedef tag##troll", "Target tag##troll"), &s_trollTag);
  if (s_trollTag < 0)
    s_trollTag = 0;
  // GIZLENDI: hedef tag uyarisi / gostergesi.
  // ImGui::SameLine();
  // if (s_trollTag <= 0)
  //   ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.0f, 1.0f), "%s",
  //                      Loc("0 = kendine gider! Hedef tag gir.",
  //                          "0 = hits yourself! Enter a target tag."));
  // else
  //   ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f),
  //                      Loc("hedef: %d", "target: %d"), s_trollTag);
  ImGui::Spacing();

  for (int i = 0; i < (int)(sizeof(kTrolls) / sizeof(kTrolls[0])); i++) {
    if (i % 2 != 0)
      ImGui::SameLine();
    if (ImGui::Button(plabel(kTrolls[i]), ImVec2(272, 30)))
      applyPreset(kTrolls[i], s_trollTag);
    // GIZLENDI: butonun ne yaptigini gosteren aciklama balonu.
    // if (ImGui::IsItemHovered())
    //   ImGui::SetTooltip("%s\n%s", kTrolls[i].eventId, kTrolls[i].desc);
  }

  // Spirit debuff silme butonlari (KENDINE) -- baslik/aciklama yok, sade butonlar.
  ImGui::Spacing();
  for (int i = 0; i < (int)(sizeof(kSpiritClean) / sizeof(kSpiritClean[0]));
       i++) {
    if (i % 2 != 0)
      ImGui::SameLine();
    if (ImGui::Button(plabel(kSpiritClean[i]), ImVec2(272, 30)))
      // TROLL butonlariyla BIREBIR ayni mantik: yukaridaki "Hedef tag"
      // kutusuna ne yazildiysa oraya ateslenir.
      applyPreset(kSpiritClean[i], s_trollTag);
  }

  // KALDIRILDI: sahte nuke butonlari. nuke_dropped.* event'lerinin
  // option'larinda HIC effect yok (sadece trigger var), bizim mekanizma ise
  // yalnizca option effect'i calistiriyor -> butonlar hicbir sey yapmiyordu.
  // Popup'i ateslemek event'in FIRE yolundan geciyor, option seciminden degil.

  // Hedefe debuff spirit yapistirma -- ayni "Hedef tag" kutusuna bagli.
  ImGui::Spacing();
  for (int i = 0; i < (int)(sizeof(kDebuffSpirit) / sizeof(kDebuffSpirit[0]));
       i++) {
    if (i % 2 != 0)
      ImGui::SameLine();
    if (ImGui::Button(plabel(kDebuffSpirit[i]), ImVec2(272, 30)))
      applyPreset(kDebuffSpirit[i], s_trollTag);
  }

  // Kukla / ilhak / eyalet -- tag kutusundaki ULKE KAZANIR.
  ImGui::Spacing();
  for (int i = 0; i < (int)(sizeof(kConquest) / sizeof(kConquest[0])); i++) {
    if (i % 2 != 0)
      ImGui::SameLine();
    if (ImGui::Button(plabel(kConquest[i]), ImVec2(272, 30)))
      applyPreset(kConquest[i], s_trollTag);
  }

  // Kaos butonlari -- ayni "Hedef tag" kutusuna bagli.
  ImGui::Spacing();
  for (int i = 0; i < (int)(sizeof(kChaos) / sizeof(kChaos[0])); i++) {
    if (i % 2 != 0)
      ImGui::SameLine();
    if (ImGui::Button(plabel(kChaos[i]), ImVec2(272, 30)))
      applyPreset(kChaos[i], s_trollTag);
  }

  // --- AGORA modu butonlari (yalnizca mod yukluyken gorunur) ---------------
  // Tespit: mod'a OZGU bir event'i ara. bftb_turkey.144 vanilla'da yok,
  // sadece Europe in Flames AGORA'da tanimli. Bulunursa mod yuklu demektir.
  // Oyun/mod degisebilecegi icin bir kez degil, ready oldugunda tazeleriz.
  static bool s_agoraLoaded = false;
  static DWORD s_agoraLastCheck = 0;
  if (ready) {
    DWORD now = GetTickCount();
    if (now - s_agoraLastCheck > 5000) {
      s_agoraLastCheck = now;
      s_agoraLoaded =
          (GameManager::LookupEventByName("bftb_turkey.144") != nullptr);
    }
  }

  if (s_agoraLoaded) {
    ImGui::Spacing();
    for (int i = 0; i < (int)(sizeof(kAgora) / sizeof(kAgora[0])); i++) {
      if (i % 2 != 0)
        ImGui::SameLine();
      if (ImGui::Button(plabel(kAgora[i]), ImVec2(272, 30)))
        applyPreset(kAgora[i], s_trollTag);
    }
  }

  if (!ready)
    ImGui::EndDisabled();

  ImGui::Spacing();
  ImGui::Separator();

  // ==========================================================================
  // GIZLENDI (kullanici tercihi): bekleyen event listesi ve elle option secme
  // bolumu. Odul kuyrugu bu listeye bakmadan calisiyor -- AutoMpRewardTick
  // GetPendingEvents()'i kendisi cagiriyor, arayuze ihtiyaci yok.
  // Geri acmak icin: #if 0  ->  #if 1
  // ==========================================================================
#if 0
  // --- Bekleyen event listesi ----------------------------------------------
  if (ImGui::Button(Loc("Listeyi Yenile", "Refresh List"), ImVec2(150, 0))) {
    s_events = GameManager::GetPendingEvents();
    s_selected = -1;
    s_lastRefresh = GetTickCount();
    snprintf(s_status, sizeof(s_status),
             Loc("%d bekleyen event", "%d pending event(s)"),
             (int)s_events.size());
  }
  ImGui::SameLine();
  ImGui::Checkbox(Loc("Otomatik (1sn)", "Auto (1s)"), &s_autoRefresh);
  ImGui::SameLine();
  ImGui::Text(Loc("Toplam: %d", "Total: %d"), (int)s_events.size());

  if (s_autoRefresh && GetTickCount() - s_lastRefresh > 1000) {
    s_events = GameManager::GetPendingEvents();
    s_lastRefresh = GetTickCount();
    if (s_selected >= (int)s_events.size())
      s_selected = -1;
  }

  ImGui::Spacing();
  ImGui::BeginChild("EventList", ImVec2(0, 130), true);
  if (s_events.empty()) {
    ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 1.0f), "%s",
                       Loc("Bekleyen event yok. Oyun ilerledikce burasi dolar.",
                           "No pending events. This fills as the game runs."));
  } else {
    ImGui::Columns(4, "evcols", true);
    ImGui::Text("Key");                                  ImGui::NextColumn();
    ImGui::Text("Event ID");                             ImGui::NextColumn();
    ImGui::Text("Option");                               ImGui::NextColumn();
    ImGui::Text(Loc("Sahip Tag", "Owner Tag"));          ImGui::NextColumn();
    ImGui::Separator();

    for (int i = 0; i < (int)s_events.size(); i++) {
      const auto &e = s_events[i];
      char label[64];
      snprintf(label, sizeof(label), "%d##ev%d", e.key, i);
      if (ImGui::Selectable(label, s_selected == i,
                            ImGuiSelectableFlags_SpanAllColumns)) {
        s_selected = i;
        s_optionIndex = 0;
      }
      ImGui::NextColumn();
      ImGui::Text("0x%08X", (unsigned)e.eventId); ImGui::NextColumn();
      ImGui::Text("%d", e.optionCount);           ImGui::NextColumn();
      ImGui::Text("%d", e.scopeCountry);          ImGui::NextColumn();
    }
    ImGui::Columns(1);
  }
  ImGui::EndChild();

  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  // --- Secili event uzerinde islem -----------------------------------------
  if (s_selected >= 0 && s_selected < (int)s_events.size()) {
    const auto &e = s_events[s_selected];
    int myTag = GameManager::GetDetectedTag();

    ImGui::Text(Loc("Secili: key=%d  eventId=0x%08X  option sayisi=%d",
                    "Selected: key=%d  eventId=0x%08X  option count=%d"),
                e.key, (unsigned)e.eventId, e.optionCount);
    ImGui::Spacing();

    ImGui::SetNextItemWidth(120);
    ImGui::InputInt(Loc("Option index", "Option index"), &s_optionIndex);
    if (s_optionIndex < 0)
      s_optionIndex = 0;
    if (e.optionCount > 0 && s_optionIndex >= e.optionCount)
      s_optionIndex = e.optionCount - 1;

    // GIZLENDI (kullanici tercihi) - s_redirectToMe daima true.
    // Geri acmak icin asagidaki blogun yorumunu kaldir:
    //
    // ImGui::Checkbox("Odulu bana yonlendir", &s_redirectToMe);
    // if (s_redirectToMe) {
    //   ImGui::SameLine();
    //   ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "(tag %d)", myTag);
    // } else {
    //   ImGui::SetNextItemWidth(120);
    //   ImGui::InputInt("Hedef tag", &s_customTag);
    // }

    ImGui::Spacing();
    if (!ready)
      ImGui::BeginDisabled();
    if (ImGui::Button(Loc("OPTION'I GONDER", "SEND OPTION"), ImVec2(220, 34))) {
      int target = s_redirectToMe ? myTag : s_customTag;
      bool ok = GameManager::SelectEventOption(e.key, s_optionIndex, target);
      snprintf(s_status, sizeof(s_status),
               Loc("Gonderim %s (key=%d opt=%d tag=%d)",
                   "Send %s (key=%d opt=%d tag=%d)"),
               ok ? Loc("BASARILI", "OK") : Loc("REDDEDILDI", "REJECTED"),
               e.key, s_optionIndex, target);
      s_events = GameManager::GetPendingEvents();
      s_selected = -1;
    }
    if (!ready)
      ImGui::EndDisabled();
  } else {
    ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 1.0f), "%s",
                       Loc("Islem yapmak icin listeden bir event secin.",
                           "Select an event from the list to act on it."));
  }
#endif // GIZLENDI: bekleyen event listesi + elle secim

  ImGui::Spacing();
  ImGui::Separator();
  // GIZLENDI (kullanici tercihi): mavi durum satiri
  // ("... istendi (tag N) - sonraki haber event'inde gelecek").
  // s_status hala doldurulmaya devam ediyor, sadece cizilmiyor.
  // if (s_status[0])
  //   ImGui::TextColored(ImVec4(0.4f, 0.8f, 1.0f, 1.0f), "%s", s_status);

  // GIZLENDI: sistemin sinirlarini anlatan not.
  // ImGui::TextColored(ImVec4(0.9f, 0.7f, 0.2f, 1.0f), "NOT:");
  // ImGui::TextWrapped(
  //     "Odulun MIKTARI event script'inde sabittir, degistirilemez. Kontrol "
  //     "edilebilen sey odulun hangi ulkeye gidecegi ve hangi option'in "
  //     "secildigi. Olmayan bir event uydurulamaz - IsValid pending "
  //     "listesinde arar ve bulamazsa komutu reddeder.");

  ImGui::EndChild();
}

static void RenderFileTransferTab() {
  using namespace Menu;
  ImGui::BeginChild("PanelFileTransfer", ImVec2(0, 0), true,
                    ImGuiWindowFlags_NoScrollbar);

  ImGui::TextColored(ImVec4(1.0f, 1.0f, 1.0f, 1.0f), "%s",
                     Loc("DOSYA TRANSFERI", "FILE TRANSFER"));
  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  const auto &st = SaveTransfer::GetStatus();

  ImGui::TextWrapped("%s",
      Loc("HOST bir save yukledigi anda LoadSaveGame calisir ve oyun save'i tum "
          "guest'lere dagitir. Biz tam o anda save'in adini (meta+32) kendi "
          "adimizla eziyoruz -> dosya karsi tarafta SENIN yazdigin ad ve "
          "uzantiyla olusur. Buton gerekmez: 'Dosya adini ez' acikken save'i "
          "yuklemen yeter.\n"
          "Bu yol HOST modunda calisir. Guest -> host yonu oyunun netcode'unda "
          "YOKTUR (en altta aciklandi).",
          "The moment the HOST loads a save, LoadSaveGame runs and the game "
          "distributes it to every guest. We overwrite the save name (meta+32) "
          "right then -> the file lands on the other side with YOUR name and "
          "extension. No button needed: just load a save with 'Override file "
          "name' on.\n"
          "This works in HOST mode. Guest -> host does not exist in the game's "
          "netcode (explained at the bottom)."));
  ImGui::Spacing();

  // --- Cozulen adresler (hepsi AOB imzasindan, hicbiri sabit degil) ---
  ImVec4 okCol(0.3f, 1.0f, 0.3f, 1.0f), badCol(1.0f, 0.4f, 0.3f, 1.0f);
  ImGui::TextColored(st.sendHooked ? okCol : badCol,
                     "LoadSaveGame  (hook) : %s  0x%llX",
                     st.sendHooked ? "OK" : "YOK",
                     (unsigned long long)st.loadSaveAddr);
  ImGui::TextColored(st.setNameAddr ? okCol : badCol,
                     "CLargeFile::SetName  : %s  0x%llX",
                     st.setNameAddr ? "OK" : "YOK",
                     (unsigned long long)st.setNameAddr);
  ImGui::TextColored(st.largeFileSendAddr ? okCol : badCol,
                     "CLargeFile::Send     : %s  0x%llX",
                     st.largeFileSendAddr ? "OK" : "YOK",
                     (unsigned long long)st.largeFileSendAddr);
  ImGui::TextColored(st.sendToPeerAddr ? okCol : badCol,
                     "SendSaveToPeer       : %s  0x%llX",
                     st.sendToPeerAddr ? "OK" : "YOK",
                     (unsigned long long)st.sendToPeerAddr);
  ImGui::TextColored(st.ctorReady ? okCol : badCol,
                     "CLargeFile::ctor     : %s  0x%llX",
                     st.ctorReady ? "OK" : "YOK",
                     (unsigned long long)st.ctorAddr);
  ImGui::Spacing();

  // --- Canli durum: gercekten bir save yakalandi mi? ---
  if (st.metaCaptures > 0) {
    ImGui::TextColored(okCol,
                       Loc("Save yakalandi: %d kez   son ad: '%s'",
                           "Saves captured: %d   last name: '%s'"),
                       st.metaCaptures, st.lastMetaName);
    ImGui::TextColored(st.lastRenameApplied ? okCol
                                            : ImVec4(0.6f, 0.6f, 0.6f, 1.0f),
                       "%s",
                       st.lastRenameApplied
                           ? Loc("  -> ad EZILDI, dagitim yeni adla gitti",
                                 "  -> name OVERRIDDEN, distributed as yours")
                           : Loc("  -> ad ezilmedi ('Dosya adini ez' kapali)",
                                 "  -> not overridden ('Override' is off)"));
  } else {
    ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.2f, 1.0f), "%s",
                       Loc("Henuz save yuklenmedi. HOST olarak lobide bir save "
                           "yukle -> ad otomatik ezilir.",
                           "No save loaded yet. Load a save as HOST in the "
                           "lobby -> the name is overridden automatically."));
  }
  ImGui::Spacing();

  ImGui::Checkbox(Loc("Dosya adini ez", "Override file name"),
                  &SaveTransfer::g_overrideEnabled);
  ImGui::Spacing();

  ImGui::SetNextItemWidth(220.f);
  ImGui::InputText(Loc("Dosya Adi", "File Name"), SaveTransfer::g_nameBuffer,
                   IM_ARRAYSIZE(SaveTransfer::g_nameBuffer));

  ImGui::SetNextItemWidth(220.f);
  ImGui::InputText(Loc("Uzanti", "Extension"), SaveTransfer::g_extBuffer,
                   IM_ARRAYSIZE(SaveTransfer::g_extBuffer));

  ImGui::Spacing();

  // GUEST -> HOST: cmd+12'yi host (1) gibi damgalar, host'a elle de gonderir.
  // Bayt teslimi CALISIR; host'un save'i YUKLEMESI calismaz (asagidaki nota
  // bak). Bu yuzden artik "teshis" olarak etiketleniyor, ozellik olarak degil.
  {
    bool fe = SaveTransfer::IsForceEveryone();
    ImGui::PushStyleColor(ImGuiCol_CheckMark, ImVec4(1.0f, 0.4f, 0.2f, 1.0f));
    if (ImGui::Checkbox(Loc("Guest -> host'a bayt gonder (TESHIS)",
                            "Guest -> push bytes to host (DIAGNOSTIC)"),
                        &fe))
      SaveTransfer::SetForceEveryone(fe);
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("%s",
          Loc("CStartFileTransfer cmd+12'yi 1 (host) damgalar ve host'a elle\n"
              "gonderir. Dosya host'a FIZIKSEL olarak ULASIR (parca sayaci\n"
              "bunu olcer) ama host onu YUKLEMEZ.\n\n"
              "Sebep: yukleme, transfer bitince kurulan bir callback ile olur;\n"
              "o callback sadece alici WAITING_FOR_GAMESTATE'teyken kurulur.\n"
              "Host otorite oldugu icin o duruma hic girmez.\n"
              "Canli test edildi - ozellik degil, olcum araci.",
              "Stamps CStartFileTransfer cmd+12 as 1 (host) and sends to the\n"
              "host manually. The file DOES physically reach the host (the\n"
              "chunk counter proves it) but the host never LOADS it.\n\n"
              "Why: loading happens in a completion callback that is only\n"
              "installed while the receiver is in WAITING_FOR_GAMESTATE.\n"
              "The host is authority and never enters that state.\n"
              "Live-tested - a measurement tool, not a feature."));

    // Parca sayaci: guest -> host bayt akisi gercekten oluyor mu?
    if (fe) {
      int sent = SaveTransfer::GetChunksSent();
      ImGui::TextColored(sent > 0 ? ImVec4(0.3f, 1.0f, 0.3f, 1.0f)
                                  : ImVec4(0.6f, 0.6f, 0.6f, 1.0f),
                         Loc("  Gonderilen parca: %d  (~%d KB)",
                             "  Chunks sent: %d  (~%d KB)"),
                         sent, sent * 16);
    }
    ImGui::Spacing();
  }

  // "Save'i Yeniden Dagit": yakalanmis meta'yi yeni adla TEKRAR yollar.
  // Normalde GEREKMEZ -- hook zaten yukleme aninda adi eziyor. Bu buton
  // sadece save yuklendikten SONRA adi degistirmek isteyince lazim.
  // UYARI: zaten yuklenmis bir meta'yi re-load ettigi icin bazen "CRASH: <ad>"
  // donebilir (oyun tarafinda; DLL ayakta kalir, SEH yakalar).
  bool ready = SaveTransfer::IsReady();
  if (!ready)
    ImGui::BeginDisabled();
  if (ImGui::Button(Loc("Save'i Yeniden Dagit (yeni adla)",
                        "Re-distribute Save (new name)"),
                    ImVec2(285, 30))) {
    SaveTransfer::TriggerUpload();
  }
  if (!ready)
    ImGui::EndDisabled();
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("%s",
        Loc("Normalde GEREKMEZ: 'Dosya adini ez' acikken save'i yuklemen\n"
            "yeterli, ad otomatik eziliyor.\n"
            "Bu buton sadece save yuklendikten SONRA adi degistirmek\n"
            "istersen lazim. Zaten yuklenmis meta'yi tekrar yukledigi icin\n"
            "bazen 'CRASH: <ad>' donebilir - DLL ayakta kalir.",
            "Normally NOT needed: with 'Override file name' on, just loading\n"
            "the save is enough - the name is overridden automatically.\n"
            "Use this only to change the name AFTER the save was loaded.\n"
            "Because it re-loads an already-loaded meta it can return\n"
            "'CRASH: <name>' - the DLL survives."));
  if (!ready)
    ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 1.0f), "%s",
                       Loc("  (once HOST olarak bir save yukle)",
                           "  (load a save as HOST first)"));

  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();
  ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.0f, 1.0f), "%s",
                     Loc("KENDI DOSYANI GONDER", "SEND YOUR OWN FILE"));
  ImGui::TextWrapped("%s",
      Loc("Diskteki dosyayi okur ve oyunun transfer hattina sokar. Karsi taraf "
          "onu save olarak isler - gecerli bir HOI4 save'i gondermek en "
          "mantiklisi. Tavan ~256 MB.",
          "Reads a file from disk and feeds it into the game's transfer path. "
          "The other side processes it as a save - sending a valid HOI4 save "
          "makes the most sense. Cap is ~256 MB."));
  ImGui::Spacing();

  ImGui::SetNextItemWidth(285.f);
  ImGui::InputText(Loc("Dosya Yolu", "File Path"), SaveTransfer::g_pathBuffer,
                   IM_ARRAYSIZE(SaveTransfer::g_pathBuffer));
  ImGui::SameLine();
  if (ImGui::Button(Loc("Gozat...", "Browse..."))) {
    // Modal dosya-secme dialog'u -> render thread'ini kilitlememek icin ayri
    // thread'de ac; secilen yolu g_pathBuffer'a yaz.
    std::thread([]() {
      char file[260] = {0};
      strncpy(file, SaveTransfer::g_pathBuffer, sizeof(file) - 1);
      OPENFILENAMEA ofn = {0};
      ofn.lStructSize = sizeof(ofn);
      ofn.lpstrFile = file;
      ofn.nMaxFile = sizeof(file);
      ofn.lpstrFilter =
          "Tum Dosyalar\0*.*\0Resim (PNG/JPG)\0*.png;*.jpg;*.jpeg\0"
          "HOI4 Save\0*.hoi4\0";
      ofn.nFilterIndex = 1;
      ofn.lpstrTitle = "Gonderilecek dosyayi sec";
      ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR |
                  OFN_EXPLORER;
      if (GetOpenFileNameA(&ofn)) {
        strncpy(SaveTransfer::g_pathBuffer, file,
                IM_ARRAYSIZE(SaveTransfer::g_pathBuffer) - 1);
        SaveTransfer::g_pathBuffer[IM_ARRAYSIZE(SaveTransfer::g_pathBuffer) - 1] =
            '\0';
      }
    }).detach();
  }

  ImGui::SetNextItemWidth(90.f);
  ImGui::InputInt(Loc("Hedef Oyuncu", "Target Peer"),
                  &SaveTransfer::g_targetPeerId);
  if (SaveTransfer::g_targetPeerId < 0)
    SaveTransfer::g_targetPeerId = 0;
  ImGui::SameLine();
  ImGui::TextDisabled("%s", st.usingOwnHandler
                                ? Loc("(kendi handler)", "(own handler)")
                                : Loc("(yakalanan handler)", "(captured)"));
  ImGui::Spacing();

  // NOT: eski "IsValid: N kez" ve "StartTransfer::Exec" teshisleri KALDIRILDI.
  // O sayaclar CStartFileTransfer::IsValid/Execute hook'larindan besleniyordu;
  // Silver-tarzi tek-hook tasarimina gecilirken o hook'lar kaldirildi, yani
  // sayaclar sonsuza kadar 0 kaliyor ve panelde "komut dagitilmiyor" gibi
  // YANLIS bir alarm gosteriyorlardi. Adresler zaten en ustte listeleniyor.

  // Gonderim SendFileFromDisk'e baglidir: o da CLargeFile::Send + SetName
  // isaretcilerini kullanir (LoadSaveGame'i DEGIL). Kapi dogru sarta baksin.
  bool canSend = (st.largeFileSendAddr != 0) && (st.setNameAddr != 0) &&
                 (SaveTransfer::IsReady() || st.ctorReady);
  if (!canSend)
    ImGui::BeginDisabled();
  if (ImGui::Button(Loc("DOSYAYI GONDER", "SEND FILE"), ImVec2(285, 32))) {
    SaveTransfer::SendFileFromDisk(SaveTransfer::g_pathBuffer);
  }
  if (!canSend)
    ImGui::EndDisabled();

  if (!canSend) {
    if (!st.largeFileSendAddr || !st.setNameAddr)
      ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.2f, 1.0f), "%s",
                         Loc("CLargeFile::Send/SetName imzasi eslesmedi",
                             "CLargeFile::Send/SetName signature missing"));
    else
      ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.2f, 1.0f), "%s",
                         Loc("Handler yok - ya host bir save yuklemeli ya da "
                             "ctor imzasi eslesmeli",
                             "No handler - either the host loads a save or the "
                             "ctor signature must match"));
  }

  if (SaveTransfer::g_lastResult[0]) {
    ImGui::Spacing();
    ImGui::TextWrapped("%s", SaveTransfer::g_lastResult);
  }

  // ── Neden guest -> host YOK: kalici aciklama ──
  // Bu duvara projede uc kez carpildi (save transfer, hotjoin, resync).
  // Panelde durmasi, ileride tekrar denenmesini onler.
  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();
  if (ImGui::CollapsingHeader(
          Loc("Neden guest -> host'a save yukletemiyoruz?",
              "Why can't a guest make the host load a save?"))) {
    ImGui::TextWrapped("%s",
        Loc("Bayt teslimi CALISIYOR: cmd+12'yi 1 damgalayinca host'un\n"
            "CStartFileTransfer::IsValid kontrolu geciliyor, parcalar host'a\n"
            "ulasiyor (yukaridaki parca sayaci bunu olcuyor).\n\n"
            "Yuklemeyen kisim su: CStartFileTransfer::Execute save'i YUKLEMEZ,\n"
            "sadece aliciyi kurar ('N parca alacagim'). Asil yukleme, transfer\n"
            "bitince calisan bir completion-callback ile olur; o callback ise\n"
            "alicinin NEDEN aldigina gore kurulur - yani alici\n"
            "WAITING_FOR_GAMESTATE durumundaysa. Host otorite oldugu icin o\n"
            "duruma hic girmez -> dosya gelir, yukleyen olmaz.\n\n"
            "Kanit: guest bir save yukledigi anda konsolda\n"
            "'[SetState] incoming=5 (WAITING_FOR_GAMESTATE)' cikiyor - oyun\n"
            "guest'i host'a GERI senkronluyor. HOI4 MP gamestate'i\n"
            "host-otoritelidir; cevrilebilir bir bayrak/checksum yok.\n"
            "Ayni duvara hotjoin ve resync'te de carpildi.",
            "Byte delivery WORKS: stamping cmd+12 as 1 passes the host's\n"
            "CStartFileTransfer::IsValid and the chunks reach the host (the\n"
            "chunk counter above measures this).\n\n"
            "What doesn't happen is loading: CStartFileTransfer::Execute does\n"
            "NOT load the save, it only sets up the receiver ('I'll get N\n"
            "chunks'). The actual load runs in a completion callback that is\n"
            "installed based on WHY the receiver is receiving - i.e. while it\n"
            "is in WAITING_FOR_GAMESTATE. The host is authority and never\n"
            "enters that state -> the file arrives, nobody loads it.\n\n"
            "Proof: the instant a guest loads a save the console prints\n"
            "'[SetState] incoming=5 (WAITING_FOR_GAMESTATE)' - the game\n"
            "re-syncs the guest BACK to the host. HOI4 MP gamestate is\n"
            "host-authoritative; there is no flag or checksum to flip.\n"
            "The same wall was hit in hotjoin and resync."));
  }

  ImGui::EndChild();
}
