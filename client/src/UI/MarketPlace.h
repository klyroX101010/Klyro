#pragma once
// Grid marketplace: search, category and price filters, sorting, paging.
#include "UiKit.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

namespace market
{
    struct State
    {
        std::string search, category = "All";
        int price = 0, sort = 0, page = 0;
    };

    inline const char* const priceLabels[] = {"Any price", "Under 50", "50 to 100", "Over 100"};
    inline const char* const sortLabels[] = {"Newest", "Price: low to high", "Price: high to low"};

    inline std::string Lower(std::string s)
    {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }
    inline long long Price(const nlohmann::json& a) { return std::max(0LL, a.value("price", 0LL)); }
    inline bool Owned(const nlohmann::json& a, const nlohmann::json& inventory)
    {
        for (const auto& item : inventory)
            if (item.value("id", 0LL) == a.value("id", 0LL)) return true;
        return false;
    }
    inline std::vector<std::string> Categories(const nlohmann::json& assets)
    {
        std::vector<std::string> result{"All"};
        for (const auto& a : assets)
        {
            const std::string type = a.value("assetType", "Item");
            if (result.size() < 8 && std::find(result.begin(), result.end(), type) == result.end())
                result.push_back(type);
        }
        return result;
    }
    // Indexes into assets, filtered and sorted.
    inline std::vector<size_t> Visible(const nlohmann::json& assets, const State& s)
    {
        std::vector<size_t> result;
        for (size_t i = 0; i < assets.size(); ++i)
        {
            const auto& a = assets[i];
            const long long p = Price(a);
            if (s.category != "All" && a.value("assetType", "Item") != s.category) continue;
            if ((s.price == 1 && p >= 50) || (s.price == 2 && (p < 50 || p > 100)) ||
                (s.price == 3 && p <= 100)) continue;
            if (Lower(a.value("name", "Item")).find(Lower(s.search)) == std::string::npos) continue;
            result.push_back(i);
        }
        if (s.sort != 0)
            std::stable_sort(result.begin(), result.end(), [&](size_t l, size_t r) {
                return s.sort == 1 ? Price(assets[l]) < Price(assets[r])
                                   : Price(assets[l]) > Price(assets[r]);
            });
        return result;
    }

    struct Layout
    {
        float sideX, gridX, gridW, cardW, cardH, bottom;
        int columns, rows;
    };
    inline Layout Measure(float x, float width, float bottom)
    {
        Layout l{};
        l.sideX = x + 20.0f;
        l.gridX = x + 180.0f;
        l.gridW = std::max(120.0f, width - 200.0f);
        l.columns = std::max(1, static_cast<int>((l.gridW + 12.0f) / 162.0f));
        l.cardW = (l.gridW - 12.0f * (l.columns - 1)) / l.columns;
        l.cardW = std::min(l.cardW, 190.0f);
        l.cardH = l.cardW + 80.0f;
        l.bottom = bottom;
        l.rows = std::max(1, static_cast<int>((bottom - 48.0f - 246.0f + 12.0f) / (l.cardH + 12.0f)));
        return l;
    }

    inline void Draw(Hud& hud, const glm::vec2& mouse, const Layout& l,
                     const nlohmann::json& assets, const nlohmann::json& inventory,
                     State& s, bool searchFocused)
    {
        ui::Field(hud, l.gridX, 200.0f, std::max(80.0f, l.gridW - 190.0f), 34.0f,
                  s.search, "Search items", searchFocused, 13.0f, 9.0f);
        ui::Button(hud, mouse, l.gridX + l.gridW - 180.0f, 200.0f, 180.0f, 34.0f,
                   sortLabels[s.sort], ui::Tone::Normal, false, 12.0f, 9.0f);

        hud.DrawText("Category", l.sideX, 206.0f, 14.0f, ui::text);
        const auto categories = Categories(assets);
        float y = 232.0f;
        for (const auto& c : categories)
        {
            ui::Button(hud, mouse, l.sideX, y, 140.0f, 28.0f, c, ui::Tone::Ghost,
                       s.category == c, 12.0f, 7.0f);
            y += 30.0f;
        }
        hud.DrawText("Price", l.sideX, y + 14.0f, 14.0f, ui::text);
        for (int i = 0; i < 4; ++i)
            ui::Button(hud, mouse, l.sideX, y + 40.0f + i * 30.0f, 140.0f, 28.0f, priceLabels[i],
                       ui::Tone::Ghost, s.price == i, 12.0f, 7.0f);

        const auto visible = Visible(assets, s);
        const int perPage = l.columns * l.rows;
        const int pages = std::max(1, (static_cast<int>(visible.size()) + perPage - 1) / perPage);
        s.page = std::clamp(s.page, 0, pages - 1);
        for (int n = 0; n < perPage && s.page * perPage + n < static_cast<int>(visible.size()); ++n)
        {
            const auto& a = assets[visible[s.page * perPage + n]];
            const float x = l.gridX + (n % l.columns) * (l.cardW + 12.0f);
            const float top = 246.0f + (n / l.columns) * (l.cardH + 12.0f);
            std::string name = a.value("name", "Item");
            const bool owned = Owned(a, inventory);
            hud.Rect(x, top, l.cardW, l.cardW, ui::surfaceRaised, 1.0f, 10.0f);
            const float icon = l.cardW * 0.5f;
            ui::Monogram(hud, x + icon * 0.5f, top + icon * 0.5f, icon,
                         glm::vec3(0.22f, 0.34f, 0.56f), name, glm::vec3(1.0f), 18.0f);
            std::string label = name;
            while (label.size() > 3 && hud.TextWidth(label + "...", 13.0f) > l.cardW) label.pop_back();
            if (label != name) label += "...";
            hud.DrawText(label, x, top + l.cardW + 6.0f, 13.0f, ui::text);
            const long long price = Price(a);
            ui::DrawIcon(hud, ui::Icon::Coin, x + 7.0f, top + l.cardW + 32.0f, 13.0f,
                         ui::gold, ui::surface);
            hud.DrawText(price ? std::to_string(price) : "Free", x + 19.0f,
                         top + l.cardW + 25.0f, 12.5f, ui::textSoft);
            ui::Button(hud, mouse, x, top + l.cardW + 46.0f, l.cardW, 30.0f,
                       owned ? "Owned" : (price ? "Buy" : "Get"),
                       owned ? ui::Tone::Normal : ui::Tone::Primary, owned, 12.5f, 8.0f);
        }
        if (visible.empty())
            hud.DrawText(assets.empty() ? "No items are available right now."
                                        : "No items match. Try another search or filter.",
                         l.gridX, 258.0f, 13.0f, ui::muted);
        if (pages > 1)
        {
            ui::Button(hud, mouse, l.gridX, l.bottom - 40.0f, 90.0f, 30.0f, "Previous");
            hud.DrawText("Page " + std::to_string(s.page + 1) + " of " + std::to_string(pages),
                         l.gridX + 104.0f, l.bottom - 33.0f, 12.0f, ui::muted);
            ui::Button(hud, mouse, l.gridX + 200.0f, l.bottom - 40.0f, 90.0f, 30.0f, "Next");
        }
    }

    // Returns the index of the asset whose Buy button was clicked, or -1.
    inline int Click(const glm::vec2& mouse, const Layout& l, const nlohmann::json& assets,
                     State& s, bool& searchClicked)
    {
        searchClicked = ui::Hot(mouse, l.gridX, 200.0f, std::max(80.0f, l.gridW - 190.0f), 34.0f);
        if (ui::Hot(mouse, l.gridX + l.gridW - 180.0f, 200.0f, 180.0f, 34.0f))
        {
            s.sort = (s.sort + 1) % 3;
            s.page = 0;
        }
        float y = 232.0f;
        for (const auto& c : Categories(assets))
        {
            if (ui::Hot(mouse, l.sideX, y, 140.0f, 28.0f)) { s.category = c; s.page = 0; }
            y += 30.0f;
        }
        for (int i = 0; i < 4; ++i)
            if (ui::Hot(mouse, l.sideX, y + 40.0f + i * 30.0f, 140.0f, 28.0f)) { s.price = i; s.page = 0; }
        if (ui::Hot(mouse, l.gridX, l.bottom - 40.0f, 90.0f, 30.0f)) --s.page;
        if (ui::Hot(mouse, l.gridX + 200.0f, l.bottom - 40.0f, 90.0f, 30.0f)) ++s.page;

        const auto visible = Visible(assets, s);
        const int perPage = l.columns * l.rows;
        s.page = std::clamp(s.page, 0, std::max(0, (static_cast<int>(visible.size()) - 1) / perPage));
        for (int n = 0; n < perPage && s.page * perPage + n < static_cast<int>(visible.size()); ++n)
        {
            const float x = l.gridX + (n % l.columns) * (l.cardW + 12.0f);
            const float top = 246.0f + (n / l.columns) * (l.cardH + 12.0f);
            if (ui::Hot(mouse, x, top + l.cardW + 46.0f, l.cardW, 30.0f))
                return static_cast<int>(visible[s.page * perPage + n]);
        }
        return -1;
    }
}
