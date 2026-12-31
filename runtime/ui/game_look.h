/*
 * The overlay's own look (overlay.cpp: the F10 menu, and through Scope / card_title the save dialog, name entry, cards
 * and menu bar; its messages over the game: Msg, below; the launcher keeps ui_theme.h's): the game's frames instead of a
 * generic app panel. Flat fills with a one-pixel rim lit on the left and bottom, clipped corners, a title tab with the section under it in small capitals, a numbered pill over each list, a
 * yellow frame on the focused row, a description box beside the list, a button strip at the bottom. Values change in
 * place, console style: "< value >" with Left / Right (keys, D-pad, left stick) or a click.
 *
 * The colours are a Look. Phantasy Star Nova's were sampled from its own frames (character creation: panels, rims, the
 * title, the yellow frame, the description box; the base HUD: gauges, the red, the button faces).
 * A game without its own uses the neutral one (Phantasy Star Nova Recomp's slate and amber).
 *
 * Rows: rows_begin, then per setting row(label, explanation[, cost]) and its control -- choice / toggle / slider, or
 * any ImGui widget -- then rows_end. A row's explanation and cost go to the description box (desc_*) while the row is
 * focused or under the mouse; with show_inline (a narrow window, no box) under its label instead.
 * Header-only C++ over Dear ImGui (and its internal header: key ownership and the nav rectangle).
 */
#ifndef ATIV_GAME_LOOK_H
#define ATIV_GAME_LOOK_H
#include "imgui.h"
#include "imgui_internal.h"
#include <cstdio>
#include <cstring>
#include <cmath>

namespace gl {
struct Look {
	ImVec4 dim, fill, box, pill, rim, rim_lit, rim_hi, band_a, band_b, title, subtitle, select, select_fill, text, muted, strip, strip_lit, gauge, gauge_bg, red, btn, btn_ink;
};
inline ImVec4 hex(unsigned v, float a = 1) { return ImVec4(((v >> 16) & 255) / 255.0f, ((v >> 8) & 255) / 255.0f, (v & 255) / 255.0f, a); }
inline const Look &nova_look() {
	static const Look l = {hex(0x05080b, 0.72f), hex(0x141e29, 0.94f), hex(0x182431, 0.96f), hex(0x121b24), hex(0x45687b), hex(0x6ca6c0), hex(0xc6e3e7),
		hex(0x10263b), hex(0x173d5d), hex(0x7de3f5), hex(0x9cf3fb), hex(0xf9f368), hex(0x253c42), hex(0xfbfcfc), hex(0xa3c4d2), hex(0x214d73),
		hex(0xa3c4d2), hex(0x82fbff), hex(0x101c21), hex(0xff6163), hex(0xc6dfe7), hex(0x24323a)};
	return l;
}
inline const Look &neutral_look() {   /* ui_theme.h's palette in the same roles */
	static const Look l = {hex(0x121419, 0.70f), hex(0x1a1d24, 0.96f), hex(0x20242c, 0.97f), hex(0x121419), hex(0x2c313b), hex(0x3d4452), hex(0x90979f),
		hex(0x1a1d24), hex(0x262b34), hex(0xf0b44c), hex(0xf5c56c), hex(0xf0b44c), hex(0x2e2a22), hex(0xe9e6df), hex(0x90979f), hex(0x20242c),
		hex(0x3d4452), hex(0xf0b44c), hex(0x121419), hex(0xe5605a), hex(0xe9e6df), hex(0x121419)};
	return l;
}
inline const Look *&cur_look() { static const Look *l = &neutral_look(); return l; }
inline const Look &L() { return *cur_look(); }
inline ImU32 col(const ImVec4 &c, float a = 1) { return ImGui::GetColorU32(ImVec4(c.x, c.y, c.z, c.w * a)); }

/* a frame: fill, a dim rim, the left and bottom edges lit; the top right corner clipped by cut px */
inline void frame(ImDrawList *dl, ImVec2 a, ImVec2 b, ImU32 fill, float cut, ImU32 rim = 0, ImU32 lit = 0) {
	if (!rim) rim = col(L().rim);
	if (!lit) lit = col(L().rim_lit);
	if (cut < 1) { dl->AddRectFilled(a, b, fill); dl->AddLine(a, ImVec2(b.x, a.y), rim); dl->AddLine(ImVec2(b.x - 0.5f, a.y), ImVec2(b.x - 0.5f, b.y), rim); }
	else {   /* (5 distinct points: a repeated one makes a zero-length edge, and the anti-aliased fringe a stray fill) */
		const ImVec2 p[5] = {a, ImVec2(b.x - cut, a.y), ImVec2(b.x, a.y + cut), b, ImVec2(a.x, b.y)};
		dl->AddConvexPolyFilled(p, 5, fill);
		dl->AddLine(a, p[1], rim); dl->AddLine(p[1], p[2], rim); dl->AddLine(p[2], b, rim);
	}
	dl->AddLine(ImVec2(a.x, b.y - 0.5f), ImVec2(b.x, b.y - 0.5f), lit); dl->AddLine(ImVec2(a.x + 0.5f, a.y), ImVec2(a.x + 0.5f, b.y), lit);
}
inline void arrow(ImDrawList *dl, ImVec2 c, float s, int dir, ImU32 colr) {   /* a small solid triangle, pointing left (-1) or right (1) */
	dl->AddTriangleFilled(ImVec2(c.x - dir * s * 0.5f, c.y - s * 0.6f), ImVec2(c.x - dir * s * 0.5f, c.y + s * 0.6f), ImVec2(c.x + dir * s * 0.5f, c.y), colr);
}
/* the numbered pill over a list (creation's "1 Select Race and Sex") */
inline void pill(int n, const char *text, float width) {
	ImDrawList *dl = ImGui::GetWindowDrawList();
	const float h = ImGui::GetFrameHeight(), r = h * 0.5f; ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + width, a.y + h);
	dl->AddRectFilled(a, b, col(L().pill), r, ImDrawFlags_RoundCornersLeft);
	{	/* (its outline by hand: AddRect with only the left corners rounded filled a stray area in ImGui 1.92.9b's anti-aliased stroke) */
		const float k = 0.5f; dl->PathArcTo(ImVec2(a.x + r, a.y + r), r - k, IM_PI * 0.5f, IM_PI * 1.5f);
		dl->PathLineTo(ImVec2(b.x - k, a.y + k)); dl->PathLineTo(ImVec2(b.x - k, b.y - k)); dl->PathStroke(col(L().rim_lit), ImDrawFlags_Closed, 1.0f);
	}
	const ImVec2 c(a.x + r, a.y + r); const float cr = r * 0.72f;
	dl->AddCircleFilled(c, cr, col(L().band_b)); dl->AddCircle(c, cr, col(L().rim_lit));
	char num[8]; std::snprintf(num, sizeof num, "%d", n); ImVec2 ns = ImGui::CalcTextSize(num);
	dl->AddText(ImVec2(c.x - ns.x * 0.5f, c.y - ns.y * 0.5f), col(L().text), num);
	dl->AddText(ImVec2(a.x + h + r * 0.4f, a.y + (h - ImGui::GetTextLineHeight()) * 0.5f), col(L().text), text);
	ImGui::Dummy(ImVec2(width, h));
}

/* ---- the description box's content: the focused (else hovered) row this frame */
struct Desc { char label[128]; char text[1024]; char cost[64]; bool any; };
inline Desc &desc_next() { static Desc d; return d; }   /* filled while the page draws */
inline Desc &desc_shown() { static Desc d; return d; }  /* the last frame's, drawn in the box */
inline bool &show_inline() { static bool v; return v; }
inline void desc_frame_end() {   /* overlay.cpp, after the page: what the box shows next */
	Desc &n = desc_next(), &s = desc_shown();
	if (n.any) s = n;
	n.any = false; n.label[0] = n.text[0] = n.cost[0] = 0;
}
inline void desc_offer(const char *label, const char *text, const char *cost, bool focused) {
	Desc &d = desc_next();
	static bool have_focus; if (!d.any) have_focus = false;
	if (d.any && have_focus && !focused) return;   /* (a focused row wins over a hovered one) */
	std::snprintf(d.label, sizeof d.label, "%s", label ? label : ""); std::snprintf(d.text, sizeof d.text, "%s", text ? text : "");
	std::snprintf(d.cost, sizeof d.cost, "%s", cost ? cost : ""); d.any = true; have_focus = focused;
}

/* ---- rows */
struct RowsState { ImGuiTable *table = nullptr; float y0 = 0; char label[128] = ""; const char *expl = nullptr; const char *cost = nullptr; bool open = false; ImGuiID key = 0; };
inline RowsState &rs() { static RowsState s; return s; }
inline ImGuiID &focused_row_last() { static ImGuiID id; return id; }   /* the row focused last frame: its fill this frame */
inline bool nav_rect_in(float y0, float y1) {   /* the keyboard / pad focus is inside this band of the current window */
	ImGuiContext &g = *GImGui; ImGuiWindow *w = ImGui::GetCurrentWindow();
	if (g.NavWindow != w || !g.NavCursorVisible || !g.NavId) return false;
	ImRect r = ImGui::WindowRectRelToAbs(w, w->NavRectRel[0]); const float c = (r.Min.y + r.Max.y) * 0.5f;
	return c >= y0 && c < y1;
}
inline void row_finish(float y1) {
	RowsState &s = rs(); if (!s.open) return; s.open = false;
	ImGui::PopStyleColor();   /* (row's: ImGui's own focus rectangle hidden in the control, the row's frame shows the focus) */
	ImGuiWindow *w = ImGui::GetCurrentWindow(); ImDrawList *dl = w->DrawList;
	const bool in_table = GImGui->CurrentTable == s.table;
	if (in_table) ImGui::TablePushBackgroundChannel();   /* (the whole row's width: a column's channel would clip it) */
	const float x0 = s.table->OuterRect.Min.x, x1 = s.table->OuterRect.Max.x, y0 = s.y0;
	const bool focused = nav_rect_in(y0, y1), hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && ImGui::IsMouseHoveringRect(ImVec2(x0, y0), ImVec2(x1, y1), false);
	dl->AddLine(ImVec2(x0, y1 - 1), ImVec2(x1, y1 - 1), col(L().rim));   /* (the row's rim: rows meet on it) */
	dl->AddLine(ImVec2(x0, y0), ImVec2(x0, y1), col(L().rim_lit));
	if (focused) {
		dl->AddRect(ImVec2(x0 + 1, y0 + 1), ImVec2(x1 - 1, y1 - 1), col(L().select), 0, 2.0f);
		dl->AddRect(ImVec2(x0 - 1, y0 - 1), ImVec2(x1 + 1, y1 + 1), col(L().select, 0.25f), 0, 1.0f);
		focused_row_last() = s.key;
	} else if (focused_row_last() == s.key && !GImGui->NavCursorVisible) focused_row_last() = 0;
	if (in_table) ImGui::TablePopBackgroundChannel();
	if (focused || hovered) desc_offer(s.label, s.expl, s.cost, focused);
}
inline bool rows_begin(const char *id) {
	if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_PadOuterX)) return false;
	ImGui::TableSetupColumn("setting", ImGuiTableColumnFlags_WidthStretch, 1.0f);
	ImGui::TableSetupColumn("control", ImGuiTableColumnFlags_WidthStretch, 1.1f);
	rs().table = ImGui::GetCurrentTable(); rs().open = false;
	return true;
}
inline void row(const char *label, const char *explanation = nullptr, const char *cost = nullptr) {
	RowsState &s = rs();
	const float pad = ImGui::GetStyle().CellPadding.y;
	ImGui::TableNextRow(0, ImGui::GetFrameHeight() + pad * 2);
	ImGui::TableNextColumn();   /* (first: the background channel's pop needs a current column) */
	row_finish(s.table->RowPosY1);
	const ImGuiID key = ImGui::GetID(label);
	ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, col(focused_row_last() == key ? L().select_fill : L().fill));
	s.open = true; s.y0 = s.table->RowPosY1; s.key = key; s.expl = explanation; s.cost = cost;
	std::snprintf(s.label, sizeof s.label, "%s", label);
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(label);
	if (cost && *cost) { ImGui::SameLine(); ImGui::PushStyleColor(ImGuiCol_Text, L().muted); ImGui::TextUnformatted(cost); ImGui::PopStyleColor(); }
	if (show_inline() && explanation && *explanation) { ImGui::PushStyleColor(ImGuiCol_Text, L().muted); ImGui::PushFont(nullptr, ImGui::GetFontSize() * 0.9f); ImGui::TextWrapped("%s", explanation); ImGui::PopFont(); ImGui::PopStyleColor(); }
	ImGui::TableNextColumn();
	ImGui::PushStyleColor(ImGuiCol_NavCursor, ImVec4(0, 0, 0, 0));   /* (popped in row_finish) */
}
inline void rows_end(void) {
	ImGuiTable *t = rs().table;
	ImGui::EndTable();
	(void)t; row_finish(ImGui::GetItemRectMax().y);
}
/* a section of rows' heading ("In the preset", "Picture"), small capitals in the subtitle colour, a note on the right */
inline void group(const char *s, const char *note = nullptr) {
	ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.35f));
	ImGui::PushStyleColor(ImGuiCol_Text, L().subtitle); ImGui::PushFont(nullptr, ImGui::GetFontSize() * 0.86f);
	char up[96]; size_t n = 0; for (; s[n] && n < sizeof up - 1; n++) up[n] = (char)((s[n] >= 'a' && s[n] <= 'z') ? s[n] - 32 : s[n]); up[n] = 0;
	ImGui::TextUnformatted(up); ImGui::PopFont(); ImGui::PopStyleColor();
	if (note) { ImGui::SameLine(); const float w = ImGui::CalcTextSize(note).x; ImGui::SetCursorPosX(ImGui::GetContentRegionMax().x - w); ImGui::PushStyleColor(ImGuiCol_Text, L().muted); ImGui::TextUnformatted(note); ImGui::PopStyleColor(); }
	ImVec2 a = ImGui::GetCursorScreenPos(); ImGui::GetWindowDrawList()->AddLine(ImVec2(a.x, a.y - 2), ImVec2(a.x + ImGui::GetContentRegionAvail().x, a.y - 2), col(L().rim));
}

/* ---- controls */
/* Left / Right for the focused item: ours (nav doesn't move sideways off it), and which way this frame */
inline int lr_step(ImGuiID id) {
	if (!ImGui::IsItemFocused() || !GImGui->NavCursorVisible) return 0;
	static const ImGuiKey left[] = {ImGuiKey_LeftArrow, ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadLStickLeft}, right[] = {ImGuiKey_RightArrow, ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadLStickRight};
	int d = 0;
	for (ImGuiKey k : left) { ImGui::SetKeyOwner(k, id); if (ImGui::IsKeyPressed(k, ImGuiInputFlags_Repeat, id)) d = -1; }
	for (ImGuiKey k : right) { ImGui::SetKeyOwner(k, id); if (ImGui::IsKeyPressed(k, ImGuiInputFlags_Repeat, id)) d = 1; }
	return d;
}
/* "< value >": one of n (labels may carry "##" ids); true when it changes. A click on the left third steps back, else on */
inline bool choice(const char *const *labels, int n, int *v) {
	ImGuiWindow *w = ImGui::GetCurrentWindow(); if (w->SkipItems || n <= 0) return false;
	const ImGuiID id = w->GetID(labels[0]);
	const float width = ImGui::GetContentRegionAvail().x, h = ImGui::GetFrameHeight();
	ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + width, a.y + h);
	ImGui::PushID(labels[0]);
	const bool clicked = ImGui::InvisibleButton("##choice", ImVec2(width, h), ImGuiButtonFlags_EnableNav);   /* (or the pad and the arrows pass over it: issue 32) */
	const ImGuiID bid = ImGui::GetItemID();
	ImGui::PopID();
	const bool hov = ImGui::IsItemHovered();
	int nv = *v < 0 ? 0 : *v >= n ? n - 1 : *v, d = lr_step(bid);
	if (clicked) d = GImGui->NavActivateId != bid && ImGui::GetIO().MousePos.x < a.x + width / 3 ? -1 : 1;   /* (pressed with a pad or Enter: on, wherever the mouse is) */
	if (d) { int t = nv + d; if (clicked && t >= n) t = 0; if (clicked && t < 0) t = n - 1; nv = t < 0 ? 0 : t >= n ? n - 1 : t; }
	ImDrawList *dl = w->DrawList; const float s = h * 0.36f;
	const ImU32 ac = col(ImGui::IsItemFocused() && GImGui->NavCursorVisible ? L().select : hov ? L().subtitle : L().rim_lit);
	if (n > 1) { arrow(dl, ImVec2(a.x + s, (a.y + b.y) * 0.5f), s, -1, nv > 0 ? ac : col(L().rim)); arrow(dl, ImVec2(b.x - s, (a.y + b.y) * 0.5f), s, 1, nv < n - 1 ? ac : col(L().rim)); }
	const char *lab = labels[nv]; const char *end = std::strstr(lab, "##"); ImVec2 ts = ImGui::CalcTextSize(lab, end);
	dl->AddText(ImVec2((a.x + b.x - ts.x) * 0.5f, a.y + (h - ts.y) * 0.5f), col(L().text), lab, end);
	(void)id;
	if (nv != *v) { *v = nv; return true; }
	return false;
}
inline bool toggle(const char *id, bool *on) {
	char a[64], b[64]; std::snprintf(a, sizeof a, "Off##%s", id); std::snprintf(b, sizeof b, "On##%s", id);
	const char *const ls[2] = {a, b};
	int v = *on ? 1 : 0;
	if (!choice(ls, 2, &v)) return false;
	*on = v != 0;
	return true;
}
/* a value bar in the HUD's gauge style, its value beside it; Left / Right step it (a twentieth; 12% when logarithmic), a drag or
 * click on the bar sets it */
inline bool slider(const char *label, float *v, float lo, float hi, const char *fmt, ImGuiSliderFlags fl = 0) {
	const float avail = ImGui::GetContentRegionAvail().x, val_w = ImGui::GetFontSize() * 4.2f, bar_w = avail - val_w;
	ImVec2 a = ImGui::GetCursorScreenPos();
	const ImVec4 clear(0, 0, 0, 0);
	ImGui::PushStyleColor(ImGuiCol_FrameBg, clear); ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, clear); ImGui::PushStyleColor(ImGuiCol_FrameBgActive, clear);
	ImGui::PushStyleColor(ImGuiCol_SliderGrab, clear); ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, clear); ImGui::PushStyleColor(ImGuiCol_Text, clear);
	ImGui::SetNextItemWidth(bar_w > 20 ? bar_w : avail);
	bool ch = ImGui::SliderFloat(label, v, lo, hi, "", fl | ImGuiSliderFlags_NoInput);
	ImGui::PopStyleColor(6);
	/* A or Enter would put ImGui's slider in an edit mode of its own, which held every other control -- the mouse's too -- until
	 * A was pressed again (issue 32). Left / Right already step it: nothing to enter */
	if (ImGui::IsItemActive() && GImGui->ActiveIdSource != ImGuiInputSource_Mouse) ImGui::ClearActiveID();
	const bool hov = ImGui::IsItemHovered() || ImGui::IsItemActive();
	const int d = ImGui::IsItemActive() ? 0 : lr_step(ImGui::GetItemID());
	if (d) {
		if (fl & ImGuiSliderFlags_Logarithmic) *v *= d > 0 ? 1.12f : 1 / 1.12f; else *v += d * (hi - lo) / 20.0f;
		if (*v < lo) *v = lo; if (*v > hi) *v = hi;
		ch = true;
	}
	ImDrawList *dl = ImGui::GetWindowDrawList();
	const float h = ImGui::GetFrameHeight(), cy = a.y + h * 0.5f, th = ImGui::GetFontSize() * 0.2f, x0 = a.x + 2, x1 = a.x + (bar_w > 20 ? bar_w : avail) - 2;
	float f = (fl & ImGuiSliderFlags_Logarithmic) && lo > 0 ? logf(*v / lo) / logf(hi / lo) : (*v - lo) / (hi - lo); f = f < 0 ? 0 : f > 1 ? 1 : f;
	dl->AddRectFilled(ImVec2(x0, cy - th), ImVec2(x1, cy + th), col(L().gauge_bg));
	dl->AddRect(ImVec2(x0, cy - th), ImVec2(x1, cy + th), col(hov ? L().rim_lit : L().rim));
	dl->AddRectFilled(ImVec2(x0, cy - th), ImVec2(x0 + (x1 - x0) * f, cy + th), col(L().gauge));
	dl->AddRectFilled(ImVec2(x0 + (x1 - x0) * f - 1.5f, cy - th * 2.2f), ImVec2(x0 + (x1 - x0) * f + 1.5f, cy + th * 2.2f), col(hov ? L().subtitle : L().text));
	char buf[64]; std::snprintf(buf, sizeof buf, fmt && *fmt ? fmt : "%.2f", *v);
	const char *shown = buf;
	const ImVec2 ts = ImGui::CalcTextSize(shown);
	dl->AddText(ImVec2(a.x + avail - ts.x, a.y + (h - ts.y) * 0.5f), col(L().text), shown);
	return ch;
}
/* the page's one strong button (Back up): the yellow of the focus frame, dark text */
inline bool primary_button(const char *label, ImVec2 size = ImVec2(0, 0)) {
	ImGui::PushStyleColor(ImGuiCol_Button, L().select); ImGui::PushStyleColor(ImGuiCol_ButtonHovered, L().subtitle);
	ImGui::PushStyleColor(ImGuiCol_ButtonActive, L().select); ImGui::PushStyleColor(ImGuiCol_Text, L().btn_ink);
	bool r = ImGui::Button(label, size);
	ImGui::PopStyleColor(4);
	return r;
}
/* the menu's ImGui colours for the frame of the game: pushed around the whole menu, popped after (count returned) */
inline int push_colors(void) {
	const Look &l = L();
	const struct { ImGuiCol c; ImVec4 v; } cs[] = {
		{ImGuiCol_Text, l.text}, {ImGuiCol_TextDisabled, l.muted}, {ImGuiCol_Button, l.box}, {ImGuiCol_ButtonHovered, l.select_fill},
		{ImGuiCol_ButtonActive, l.band_b}, {ImGuiCol_FrameBg, l.gauge_bg}, {ImGuiCol_FrameBgHovered, l.select_fill}, {ImGuiCol_FrameBgActive, l.band_b},
		{ImGuiCol_Header, l.select_fill}, {ImGuiCol_HeaderHovered, l.select_fill}, {ImGuiCol_HeaderActive, l.band_b}, {ImGuiCol_Separator, l.rim},
		{ImGuiCol_Border, l.rim}, {ImGuiCol_NavCursor, l.select}, {ImGuiCol_TextLink, l.subtitle}, {ImGuiCol_ScrollbarGrab, l.rim},
		{ImGuiCol_ScrollbarGrabHovered, l.rim_lit}, {ImGuiCol_TableRowBgAlt, ImVec4(1, 1, 1, 0.02f)}, {ImGuiCol_TableBorderLight, l.rim},
		{ImGuiCol_PopupBg, l.box}, {ImGuiCol_CheckMark, l.gauge}, {ImGuiCol_SliderGrab, l.gauge}, {ImGuiCol_SliderGrabActive, l.subtitle}};
	for (const auto &c : cs) ImGui::PushStyleColor(c.c, c.v);
	return (int)(sizeof cs / sizeof cs[0]);
}

/* ---- the other screens (the save dialog, the name editor, the quit, layout, touch and shader cards, the menu bar): the
 * same font, colours and square frames. A Scope around a screen's ImGui code; card_title as its first line */
inline ImVec4 alpha(const ImVec4 &c, float a) { return ImVec4(c.x, c.y, c.z, c.w * a); }
struct Scope {
	int ncol = 0, nvar = 0; bool font = false;
	Scope(ImFont *f, float size) {
		ImGui::PushFont(f, size); font = true;   /* (f null: the current face at that size) */
		ncol = push_colors();
		const Look &l = L();
		const struct { ImGuiCol c; ImVec4 v; } cs[] = {{ImGuiCol_WindowBg, l.box}, {ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0)}, {ImGuiCol_PlotHistogram, l.gauge},
			{ImGuiCol_MenuBarBg, l.band_a}, {ImGuiCol_ModalWindowDimBg, l.dim},
			{ImGuiCol_Button, l.fill}, {ImGuiCol_ButtonHovered, l.select_fill}, {ImGuiCol_Border, l.rim_lit}};   /* (a card's buttons: darker than the card, with a rim) */
		for (const auto &c : cs) { ImGui::PushStyleColor(c.c, c.v); ncol++; }
		ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0); ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0); ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0);
		ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 0); ImGui::PushStyleVar(ImGuiStyleVar_GrabRounding, 0); ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
		ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
		nvar = 7;
	}
	~Scope() { ImGui::PopStyleVar(nvar); ImGui::PopStyleColor(ncol); if (font) ImGui::PopFont(); }
};
/* a card's title: the description box's header strip across the window's top (rim_hi above and below), the title on it in
 * the title colour; call first inside the window */
inline void card_title(const char *title, float size) {
	ImGuiWindow *w = ImGui::GetCurrentWindow(); ImDrawList *dl = w->DrawList;
	const float pad = ImGui::GetStyle().WindowPadding.y, h = size + pad * 1.1f;
	const ImVec2 a = w->Pos, b(w->Pos.x + w->Size.x, w->Pos.y + h);
	dl->AddRectFilledMultiColor(a, b, col(L().band_a), col(L().band_b), col(L().band_b), col(L().band_a));
	dl->AddLine(ImVec2(a.x, a.y + 1), ImVec2(b.x, a.y + 1), col(L().rim_hi), 2.0f);
	dl->AddLine(ImVec2(a.x, b.y), ImVec2(b.x, b.y), col(L().rim_hi));
	ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, a.y + (h - size) * 0.5f));
	ImGui::PushFont(nullptr, size); ImGui::PushStyleColor(ImGuiCol_Text, L().title);
	ImGui::TextUnformatted(title);
	ImGui::PopStyleColor(); ImGui::PopFont();
	ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, b.y + pad * 0.8f));
}
inline void muted_wrapped(const char *s) { ImGui::PushStyleColor(ImGuiCol_Text, L().muted); ImGui::TextWrapped("%s", s); ImGui::PopStyleColor(); }
/* ---- the messages over the game: a line at the left edge, a band across the middle and a window that asks (overlay.cpp).
 * Phantasy Star Nova's are its own forms, measured in its pictures: the band of "The following quest has begun", the window of
 * "Start the current quest?" with its choices one under another, the dark key pictures of its menus' legend. Sizes are in the
 * game's own units (960 x 544), k points each */
struct Msg { ImVec4 fill, glow, line, line_out, rim, rim_out, inner, corner, corner_out, sel, sel_hi, row, row_hi, text, soft, edge, key, key_rim; };
inline const Msg &M() {
	static const Msg nova = {hex(0x1a2532), hex(0x35506d), hex(0x7096a8), hex(0x1e3644), hex(0x8db6d4), hex(0x183e64), hex(0x3e7ab0), hex(0xdeeefa), hex(0x3e76a8),
		hex(0xb0a848), hex(0xeee8b2), hex(0x4a5e69), hex(0x6e8a96), hex(0xf0f2f2), hex(0xc4d0d6), hex(0x0c1016), hex(0x24222a), hex(0xb0b4bc)};
	static const Msg neutral = {hex(0x1a1d24), hex(0x2c313b), hex(0x5a6270), hex(0x121419), hex(0x90979f), hex(0x121419), hex(0x3d4452), hex(0xe9e6df), hex(0x3d4452),
		hex(0xf0b44c), hex(0xf5c56c), hex(0x3d4452), hex(0x90979f), hex(0xe9e6df), hex(0xb4b8bd), hex(0x0c0e12), hex(0x24262c), hex(0x90979f)};
	return cur_look() == &nova_look() ? nova : neutral;
}
inline ImVec4 mix(const ImVec4 &a, const ImVec4 &b, float t) { return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t); }
inline void text_edge(ImDrawList *dl, ImFont *f, float size, ImVec2 p, const char *s, const char *e, const ImVec4 &c, float k, float a) {   /* the game's letters: a thin dark edge around them */
	const float r = fmaxf(1.0f, 0.8f * k), d = r * 0.71f; const ImU32 ink = col(M().edge, a * 0.85f);
	const ImVec2 o[8] = {{-r, 0}, {r, 0}, {0, -r}, {0, r}, {-d, -d}, {d, -d}, {-d, d}, {d, d}};
	for (const ImVec2 &q : o) dl->AddText(f, size, ImVec2(p.x + q.x, p.y + q.y), ink, s, e);
	dl->AddText(f, size, p, col(c, a), s, e);
}
inline void key_cap(ImDrawList *dl, ImFont *f, float size, ImVec2 a, ImVec2 b, const char *s, const char *e, float k, float al) {
	dl->AddRectFilled(a, b, col(M().key, al), 3 * k); dl->AddRect(a, b, col(M().key_rim, al), 3 * k, 0, fmaxf(1.0f, 0.8f * k));
	const ImVec2 t = f->CalcTextSizeA(size, FLT_MAX, 0.0f, s, e);
	dl->AddText(f, size, ImVec2((a.x + b.x - t.x) * 0.5f, (a.y + b.y - t.y) * 0.5f), IM_COL32(255, 255, 255, (int)(255 * al)), s, e);
}
inline void line_shade(ImDrawList *dl, float x0, float x1, float xe, float cy, float half, float a) {   /* a soft dark ground behind a line, gone by xe and at its top and bottom */
	const ImVec4 c = hex(0x080e16);
	const float ys[5] = {-1.0f, -0.62f, 0, 0.62f, 1.0f}, as[5] = {0, 0.78f, 1, 0.78f, 0};
	for (int i = 0; i < 4; i++) {
		const float ya = cy + ys[i] * half, yb = cy + ys[i + 1] * half; const ImU32 ca = col(c, as[i] * a), cb = col(c, as[i + 1] * a), z = col(c, 0);
		dl->AddRectFilledMultiColor(ImVec2(x0, ya), ImVec2(x1, yb), ca, ca, cb, cb);
		dl->AddRectFilledMultiColor(ImVec2(x1, ya), ImVec2(xe, yb), ca, z, z, cb);
	}
}
inline void band(ImDrawList *dl, float x0, float x1, float cy, float half, float k) {   /* across the whole window, a light line at its top and bottom, blue fading inwards from them */
	const float y0 = floorf(cy - half), y1 = ceilf(cy + half), px = fmaxf(1.0f, roundf(k)), depth = fminf(13 * k, (y1 - y0) * 0.5f);
	dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), col(M().fill, 0.965f));
	const int n = 6;
	for (int i = 0; i < n; i++) {
		const ImU32 ca = col(M().glow, powf(1 - (float)i / n, 1.7f)), cb = col(M().glow, powf(1 - (float)(i + 1) / n, 1.7f)); const float a = depth * i / n, b = depth * (i + 1) / n;
		dl->AddRectFilledMultiColor(ImVec2(x0, y0 + a), ImVec2(x1, y0 + b), ca, ca, cb, cb);
		dl->AddRectFilledMultiColor(ImVec2(x0, y1 - b), ImVec2(x1, y1 - a), cb, cb, ca, ca);
	}
	const float o = fmaxf(1.0f, roundf(px * 0.5f));
	dl->AddRectFilled(ImVec2(x0, y0 - o), ImVec2(x1, y0 + px + o), col(M().line_out)); dl->AddRectFilled(ImVec2(x0, y1 - px - o), ImVec2(x1, y1 + o), col(M().line_out));
	dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y0 + px), col(M().line)); dl->AddRectFilled(ImVec2(x0, y1 - px), ImVec2(x1, y1), col(M().line));
}
inline void corner_piece(ImDrawList *dl, ImVec2 c, float sx, float sy, const float (*q)[2], int n, float k, ImU32 colr) {   /* a shape given for the top left corner, mirrored into any (the points stay clockwise: the soft edge goes outwards) */
	ImVec2 p[8]; const bool flip = sx * sy < 0;
	for (int i = 0; i < n; i++) p[flip ? n - 1 - i : i] = ImVec2(c.x + sx * q[i][0] * k, c.y + sy * q[i][1] * k);
	dl->AddConcavePolyFilled(p, n, colr);
}
inline void ask_frame(ImDrawList *dl, ImVec2 a, ImVec2 b, float k) {   /* the window: a light rim, blue fading inwards, a pale piece on each corner */
	const auto box = [&](float in, const ImVec4 &c) { dl->AddRectFilled(ImVec2(a.x + in * k, a.y + in * k), ImVec2(b.x - in * k, b.y - in * k), col(c), fmaxf(0.0f, 4.5f - in * 0.3f) * k); };
	box(0, M().rim_out); box(1, M().rim); box(2, mix(M().inner, M().rim, 0.15f));
	for (int i = 0; i <= 20; i++) box(2.5f + i * 0.65f, mix(M().fill, M().inner, powf(1 - i / 20.0f, 1.25f)));
	static const float under[8][2] = {{-2, 3}, {3, -2}, {34, -2}, {31, 3}, {5, 3}, {3, 5}, {3, 24}, {-2, 27}}, piece[8][2] = {{-1, 3.5f}, {3.5f, -1}, {32, -1}, {30, 2}, {4.5f, 2}, {2, 4.5f}, {2, 23}, {-1, 25}};
	for (int i = 0; i < 4; i++) {
		const float sx = i & 1 ? -1.0f : 1.0f, sy = i & 2 ? -1.0f : 1.0f; const ImVec2 c(i & 1 ? b.x : a.x, i & 2 ? b.y : a.y);
		corner_piece(dl, c, sx, sy, under, 8, k, col(M().corner_out)); corner_piece(dl, c, sx, sy, piece, 8, k, col(M().corner));
	}
}
inline void ask_row(ImDrawList *dl, ImVec2 a, ImVec2 b, bool on, float k) {   /* a choice; the one you are on with a yellow edge */
	if (on) for (int i = 0; i < 5; i++) { const float g = (2.5f - i * 0.5f) * k; dl->AddRectFilled(ImVec2(a.x - g, a.y - g), ImVec2(b.x + g, b.y + g), col(mix(M().fill, M().sel, 0.09f * (i + 1))), 4 * k); }
	dl->AddRectFilled(a, b, col(on ? mix(M().fill, M().sel, 0.14f) : M().fill), 2.5f * k);
	if (on) dl->AddRectFilled(ImVec2(a.x + 4.5f * k, a.y + 4.5f * k), ImVec2(b.x - 4.5f * k, b.y - 4.5f * k), col(mix(M().fill, M().sel, 0.04f)), 1.5f * k);
	dl->AddRect(a, b, col(on ? M().sel : M().row), 2.5f * k, 0, (on ? 1.6f : 1.1f) * k);
	static const float end[8][2] = {{0, 7}, {0, 1.5f}, {1.5f, 0}, {13, 0}, {10, 2}, {3, 2}, {2, 3}, {2, 6}};
	corner_piece(dl, a, 1, 1, end, 8, k, col(on ? M().sel_hi : M().row_hi)); corner_piece(dl, b, -1, -1, end, 8, k, col(on ? M().sel_hi : M().row_hi));
}
}   /* namespace gl */
#endif
