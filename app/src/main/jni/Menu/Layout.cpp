// Layout.cpp — Libtool 1.0-dev (Workstream 4, 30 Nov 2026)
//
// Implementasi helper layout ala ARTIFEX — struktur saja, warna ikut
// tema aktif (lihat Layout.h). Semua ukuran memakai style aktif
// (FramePadding / ItemSpacing) supaya ikut skala font.

#include "Menu/Layout.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>

namespace Layout
{

bool SidebarItem(Icons::Tab icon, const char *label, int badge, bool selected)
{
    ImGuiStyle &style = ImGui::GetStyle();
    const float iconSize = ImGui::GetTextLineHeight();
    const float availW = ImGui::GetContentRegionAvail().x;

    ImVec2 cursor = ImGui::GetCursorScreenPos();
    const float rowH = iconSize + style.FramePadding.y * 2.0f;

    // Latar baris: aksen redup bila selected, transparan bila tidak.
    ImDrawList *dl = ImGui::GetWindowDrawList();
    if (selected)
    {
        const ImU32 bg = ImGui::GetColorU32(ImGuiCol_ButtonHovered, 0.35f);
        dl->AddRectFilled(cursor, ImVec2(cursor.x + availW, cursor.y + rowH), bg, 4.0f);
        // Bar aksen di kiri (ala ARTIFEX).
        const ImU32 accent = ImGui::GetColorU32(ImGuiCol_ButtonHovered);
        dl->AddRectFilled(cursor, ImVec2(cursor.x + 3.0f, cursor.y + rowH), accent, 2.0f);
    }

    // Area klik tak terlihat menutupi seluruh baris.
    char id[64]{0};
    std::snprintf(id, sizeof(id), "##sidebar_%s", label);
    ImGui::PushID(id);
    const bool clicked = ImGui::InvisibleButton("##row", ImVec2(availW, rowH));
    ImGui::PopID();

    // Ikon + label digambar di atas tombol tak terlihat.
    const ImU32 col = ImGui::GetColorU32(selected ? ImGuiCol_ButtonHovered : ImGuiCol_Text);
    const ImU32 gold = IM_COL32(255, 212, 121, 255); // detail emas ikon (REDESIGN §7)
    const float padX = style.FramePadding.x + 4.0f;
    Icons::DrawTabIcon(icon, dl, ImVec2(cursor.x + padX, cursor.y + style.FramePadding.y),
                       iconSize, col, gold);
    dl->AddText(ImVec2(cursor.x + padX + iconSize + 8.0f,
                       cursor.y + style.FramePadding.y + (iconSize - ImGui::GetTextLineHeight()) * 0.5f),
                ImGui::GetColorU32(ImGuiCol_Text), label);

    // Badge jumlah di kanan (ala ARTIFEX: lingkaran + angka).
    if (badge >= 0)
    {
        char badgeText[16]{0};
        std::snprintf(badgeText, sizeof(badgeText), "%d", badge);
        const ImVec2 ts = ImGui::CalcTextSize(badgeText);
        const float r = ts.y * 0.5f + 4.0f;
        const ImVec2 center(cursor.x + availW - r - 6.0f, cursor.y + rowH * 0.5f);
        dl->AddCircleFilled(center, r, ImGui::GetColorU32(ImGuiCol_ButtonHovered, 0.5f), 20);
        dl->AddText(ImVec2(center.x - ts.x * 0.5f, center.y - ts.y * 0.5f),
                    ImGui::GetColorU32(ImGuiCol_Text), badgeText);
    }
    return clicked;
}

void SectionHeader(const char *title)
{
    ImGuiStyle &style = ImGui::GetStyle();
    const float lineH = ImGui::GetTextLineHeight();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 cursor = ImGui::GetCursorScreenPos();
    // Bar aksen vertikal + judul kapital.
    const ImU32 accent = ImGui::GetColorU32(ImGuiCol_ButtonHovered);
    dl->AddRectFilled(cursor, ImVec2(cursor.x + 3.0f, cursor.y + lineH), accent, 1.0f);
    ImGui::Dummy(ImVec2(9.0f, 0.0f));
    ImGui::SameLine(0.0f, 0.0f);
    // Judul ditulis huruf kapital (tanpa mengubah string asli).
    std::string upper = title ? title : "";
    for (char &c : upper)
        c = (char)std::toupper((unsigned char)c);
    ImGui::TextColored(style.Colors[ImGuiCol_Text], "%s", upper.c_str());
    ImGui::Separator();
}

bool SliderRowInt(const char *label, int *v, int vMin, int vMax, const char *fmt,
                  float labelWidth, float valueWidth)
{
    ImGuiStyle &style = ImGui::GetStyle();
    if (labelWidth <= 0.0f)
    {
        // Perilaku lama (tidak berubah): slider mengisi lebar di kiri
        // label, label di kanan; nilai format tampil di dalam slider.
        const float labelW = ImGui::CalcTextSize(label).x + style.ItemSpacing.x;
        ImGui::SetNextItemWidth(std::max(60.0f, ImGui::GetContentRegionAvail().x - labelW));
        char id[96]{0};
        std::snprintf(id, sizeof(id), "##slider_%s", label);
        const bool changed = ImGui::SliderInt(id, v, vMin, vMax, fmt);
        ImGui::SameLine(0.0f, style.ItemSpacing.x);
        ImGui::Text("%s", label);
        return changed;
    }
    // Varian kolom tetap (fix round 3, layout): [label | slider | nilai].
    // Nilai TIDAK lagi tertulis di dalam slider (fmt ""): dengan nilai
    // di tengah frame, teks menimpa tepi grab — separuh di atas grab
    // lavender, separuh di atas frame gelap ("nilai di tengah" di
    // screenshot HP). Nilai kini di kolom tetap rata kanan di kanan.
    const float spacing = style.ItemSpacing.x;
    const float startX = ImGui::GetCursorPosX();
    const float avail = ImGui::GetContentRegionAvail().x;
    float valW = valueWidth;
    if (!(valW > 0.0f))
    {
        char maxBuf[64]{0};
        std::snprintf(maxBuf, sizeof(maxBuf), fmt, vMax);
        valW = ImGui::CalcTextSize(maxBuf).x;
    }
    const float sliderW = std::max(60.0f, avail - labelWidth - spacing - valW - spacing);
    // Label rata kiri di kolom tetap, sejajar vertikal dengan slider
    // (AlignTextToFramePadding = pola ImGui untuk teks di samping
    // widget setinggi frame).
    ImGui::AlignTextToFramePadding();
    ImGui::Text("%s", label);
    ImGui::SameLine(0.0f, 0.0f);
    ImGui::SetCursorPosX(startX + labelWidth + spacing);
    ImGui::SetNextItemWidth(sliderW);
    char id[96]{0};
    std::snprintf(id, sizeof(id), "##slider_%s", label);
    const bool changed = ImGui::SliderInt(id, v, vMin, vMax, "");
    ImGui::SameLine(0.0f, spacing);
    char valBuf[64]{0};
    std::snprintf(valBuf, sizeof(valBuf), fmt, *v);
    const float textW = ImGui::CalcTextSize(valBuf).x;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (valW - textW));
    ImGui::Text("%s", valBuf);
    return changed;
}

bool SliderRowFloat(const char *label, float *v, float vMin, float vMax, const char *fmt,
                    float labelWidth, float valueWidth)
{
    ImGuiStyle &style = ImGui::GetStyle();
    if (labelWidth <= 0.0f)
    {
        const float labelW = ImGui::CalcTextSize(label).x + style.ItemSpacing.x;
        ImGui::SetNextItemWidth(std::max(60.0f, ImGui::GetContentRegionAvail().x - labelW));
        char id[96]{0};
        std::snprintf(id, sizeof(id), "##slider_%s", label);
        const bool changed = ImGui::SliderFloat(id, v, vMin, vMax, fmt);
        ImGui::SameLine(0.0f, style.ItemSpacing.x);
        ImGui::Text("%s", label);
        return changed;
    }
    const float spacing = style.ItemSpacing.x;
    const float startX = ImGui::GetCursorPosX();
    const float avail = ImGui::GetContentRegionAvail().x;
    float valW = valueWidth;
    if (!(valW > 0.0f))
    {
        char maxBuf[64]{0};
        std::snprintf(maxBuf, sizeof(maxBuf), fmt, vMax);
        valW = ImGui::CalcTextSize(maxBuf).x;
    }
    const float sliderW = std::max(60.0f, avail - labelWidth - spacing - valW - spacing);
    ImGui::AlignTextToFramePadding();
    ImGui::Text("%s", label);
    ImGui::SameLine(0.0f, 0.0f);
    ImGui::SetCursorPosX(startX + labelWidth + spacing);
    ImGui::SetNextItemWidth(sliderW);
    char id[96]{0};
    std::snprintf(id, sizeof(id), "##slider_%s", label);
    const bool changed = ImGui::SliderFloat(id, v, vMin, vMax, "");
    ImGui::SameLine(0.0f, spacing);
    char valBuf[64]{0};
    std::snprintf(valBuf, sizeof(valBuf), fmt, *v);
    const float textW = ImGui::CalcTextSize(valBuf).x;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (valW - textW));
    ImGui::Text("%s", valBuf);
    return changed;
}

void StatusBanner(const char *text, bool on)
{
    const ImU32 bg = on ? ImGui::GetColorU32(ImGuiCol_ButtonHovered, 0.85f)
                        : ImGui::GetColorU32(ImGuiCol_FrameBg, 1.0f);
    const ImVec2 cursor = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    const float h = ImGui::GetTextLineHeight() + ImGui::GetStyle().FramePadding.y * 2.0f;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(cursor, ImVec2(cursor.x + w, cursor.y + h), bg, 4.0f);
    const ImVec2 ts = ImGui::CalcTextSize(text);
    dl->AddText(ImVec2(cursor.x + (w - ts.x) * 0.5f, cursor.y + (h - ts.y) * 0.5f),
                ImGui::GetColorU32(ImGuiCol_Text), text);
    ImGui::Dummy(ImVec2(w, h));
}

void Footer(const char *left, const char *right)
{
    ImGui::Separator();
    ImGui::TextDisabled("%s", left ? left : "");
    if (right && right[0] != '\0')
    {
        const float rightW = ImGui::CalcTextSize(right).x;
        ImGui::SameLine();
        ImGui::SetCursorPosX(ImGui::GetWindowWidth() - rightW -
                             ImGui::GetStyle().WindowPadding.x);
        ImGui::TextDisabled("%s", right);
    }
}

} // namespace Layout
