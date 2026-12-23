#include "stdafx.h"
#include "musicbrainz.h"
#include "ufid.h"
#include <foobar2000/SDK/coreDarkMode.h>
#include <foobar2000/SDK/app_close_blocker.h>
#include <map>
#include <set>
#include <sstream>
#include <atomic>

namespace lbz::mb::tagger
{
using namespace std;
using Values = vector<string>;
using Tags = map<string, Values>;
const string albumID = "MUSICBRAINZ_ALBUMID", recID = "MUSICBRAINZ_TRACKID", trackID = "MUSICBRAINZ_RELEASETRACKID";
string lower(string s)
{
	for (auto &c : s)
		c = (char)tolower((unsigned char)c);
	return s;
}
string get(const Tags &t, const string &k)
{
	auto i = t.find(k);
	return i == t.end() || i->second.empty() ? "" : i->second.front();
}
string join(const Values &v)
{
	string s;
	for (auto &x : v)
	{
		if (!s.empty())
			s += " | ";
		s += x;
	}
	return s;
}
string str(const json &j, const char *k)
{
	auto i = j.find(k);
	if (i == j.end())
		return {};
	return i->is_string() ? i->get<string>() : i->is_number() ? i->dump() : "";
}
Tags snapshot(const file_info &info)
{
	Tags t;
	for (size_t i = 0; i < info.meta_get_count(); ++i)
	{
		string k = info.meta_enum_name(i);
		for (auto &c : k)
			c = (char)toupper((unsigned char)c);
		for (size_t n = 0; n < info.meta_enum_value_count(i); ++n)
			t[k].push_back(info.meta_enum_value(i, n));
	}
	return t;
}
string key(const Tags &t, string k)
{
	static const map<string, string> aliases = {{albumID, "MUSICBRAINZ ALBUM ID"},
	                                            {recID, "MUSICBRAINZ TRACK ID"},
	                                            {trackID, "MUSICBRAINZ RELEASE TRACK ID"},
	                                            {"MUSICBRAINZ_RELEASEGROUPID", "MUSICBRAINZ RELEASE GROUP ID"},
	                                            {"MUSICBRAINZ_ARTISTID", "MUSICBRAINZ ARTIST ID"},
	                                            {"MUSICBRAINZ_ALBUMARTISTID", "MUSICBRAINZ ALBUM ARTIST ID"},
	                                            {"ARTISTSORT", "ARTISTSORTORDER"},
	                                            {"ALBUMARTISTSORT", "ALBUMARTISTSORTORDER"},
	                                            {"ALBUM ARTIST", "ALBUMARTIST"}};
	auto i = aliases.find(k);
	return i != aliases.end() && t.count(i->second) && !t.count(k) ? i->second : k;
}
string credit(json &j, Tags &t, bool album = false)
{
	string name, sortName;
	for (auto &c : j["artist-credit"])
	{
		auto &a = c["artist"];
		auto glue = str(c, "joinphrase");
		name += str(c, "name") + glue;
		sortName += str(a, "sort-name") + glue;
		if (!str(a, "id").empty())
			t[album ? "MUSICBRAINZ_ALBUMARTISTID" : "MUSICBRAINZ_ARTISTID"].push_back(str(a, "id"));
		if (!album)
			t["ARTISTS"].push_back(str(c, "name"));
	}
	if (!name.empty())
		t[album ? "ALBUM ARTIST" : "ARTIST"] = {name};
	if (!sortName.empty())
		t[album ? "ALBUMARTISTSORT" : "ARTISTSORT"] = {sortName};
	return name;
}
struct Track
{
	Tags tags;
	double seconds = 0;
};
struct Release
{
	string id, name;
	vector<Track> tracks;
};
Release parse(json j)
{
	Release r;
	Tags base;
	r.id = str(j, "id");
	if (!is_uuid(r.id.c_str()))
		throw runtime_error("Invalid release response");
	r.name = credit(j, base, true) + " - " + str(j, "title") + " (" + str(j, "date") + " " + str(j, "country") + ")";
	base[albumID] = {r.id};
	base["ALBUM"] = {str(j, "title")};
	base["DATE"] = {str(j, "date")};
	base["RELEASECOUNTRY"] = {str(j, "country")};
	base["BARCODE"] = {str(j, "barcode")};
	base["RELEASESTATUS"] = {lower(str(j, "status"))};
	auto &rg = j["release-group"];
	base["MUSICBRAINZ_RELEASEGROUPID"] = {str(rg, "id")};
	base["ORIGINALDATE"] = {str(rg, "first-release-date")};
	base["RELEASETYPE"] = {lower(str(rg, "primary-type"))};
	base["TOTALDISCS"] = {to_string(j["media"].size())};
	for (auto &l : j["label-info"])
	{
		if (!str(l, "catalog-number").empty())
			base["CATALOGNUMBER"].push_back(str(l, "catalog-number"));
		if (!str(l["label"], "name").empty())
			base["LABEL"].push_back(str(l["label"], "name"));
	}
	for (auto &m : j["media"])
		for (auto &x : m["tracks"])
		{
			auto &rec = x["recording"];
			Tags t = base;
			if (credit(x, t).empty())
				credit(rec, t);
			t["TITLE"] = {str(x, "title").empty() ? str(rec, "title") : str(x, "title")};
			t["TRACKNUMBER"] = {str(x, "position")};
			t["TOTALTRACKS"] = {str(m, "track-count")};
			t["DISCNUMBER"] = {str(m, "position")};
			t["DISCSUBTITLE"] = {str(m, "title")};
			t["MEDIA"] = {str(m, "format")};
			t[recID] = {str(rec, "id")};
			t[trackID] = {str(x, "id")};
			for (auto &code : rec["isrcs"])
				if (code.is_string())
					t["ISRC"].push_back(code.get<string>());
			for (auto it = t.begin(); it != t.end();)
				if (it->second.empty() || it->second.front().empty())
					it = t.erase(it);
				else
					++it;
			r.tracks.push_back({move(t), atof(str(x, "length").c_str()) / 1000});
		}
	if (r.tracks.empty())
		throw runtime_error("No release tracks found");
	return r;
}
struct File
{
	metadb_handle_ptr h;
	Tags old, overrides;
	set<string> keep;
	string name, why, hidden;
	t_filestats stats{};
	double seconds = 0;
	int match = -1;
	bool checked = true;
	string value(string k) const
	{
		return get(old, key(old, k));
	}
	void reset()
	{
		overrides.clear();
		keep.clear();
	}
};
struct Group
{
	string name, id, status;
	vector<File> files;
	shared_ptr<Release> release;
	unsigned generation = 0;
};
int score(const File &f, const Track &x)
{
	auto same = [&](string k) { return !f.value(k).empty() && lower(f.value(k)) == lower(get(x.tags, k)); };
	string rec = f.hidden.empty() ? f.value(recID) : f.hidden;
	if (!rec.empty() && lower(rec) != get(x.tags, recID))
		return 0;
	if (!f.value(trackID).empty() && !same(trackID))
		return 0;
	int n = same(trackID) ? 1000 : !rec.empty() ? 300 : 0;
	if (same("TITLE"))
		n += 55;
	if (same("ARTIST"))
		n += 12;
	if (atoi(f.value("TRACKNUMBER").c_str()) == atoi(get(x.tags, "TRACKNUMBER").c_str()))
		n += 24;
	if (!f.value("DISCNUMBER").empty())
		n += atoi(f.value("DISCNUMBER").c_str()) == atoi(get(x.tags, "DISCNUMBER").c_str()) ? 14 : -60;
	if (x.seconds && f.seconds)
		n += abs(x.seconds - f.seconds) < 3 ? 22 : abs(x.seconds - f.seconds) > 12 ? -45 : 0;
	return n;
}
// Only claim unambiguous mutual best pairs. Ties and collisions stay visible.
void match(Group &g)
{
	auto &tracks = g.release->tracks;
	vector<int> best(tracks.size()), second(tracks.size());
	for (auto &f : g.files)
	{
		f.reset();
		f.match = -1;
		int top = 0, next = 0;
		for (int i = 0; i < (int)tracks.size(); ++i)
		{
			int n = score(f, tracks[i]);
			if (n > best[i])
			{
				second[i] = best[i];
				best[i] = n;
			}
			else
				second[i] = max(second[i], n);
			if (n > top)
			{
				next = top;
				top = n;
				f.match = i;
			}
			else
				next = max(next, n);
		}
		if (top < 65 || top - next < 10)
			f.match = -1;
		f.why = f.match < 0 ? "Review" : top >= 900 ? "Track ID" : top >= 250 ? "Recording ID" : "Metadata";
	}
	for (auto &f : g.files)
		if (f.match >= 0 && score(f, tracks[f.match]) <= second[f.match] + 9)
		{
			f.match = -1;
			f.why = "Collision";
		}
}
struct Patch
{
	metadb_handle_ptr h;
	Tags old, delta;
	t_filestats stats;
};
void write(file_info &info, const Tags &delta)
{
	for (auto &[k, v] : delta)
	{
		info.meta_remove_field(k.c_str());
		for (auto &x : v)
			info.meta_add(k.c_str(), x.c_str());
	}
}
struct Done : completion_notify
{
	function<void()> fn;
	explicit Done(function<void()> f) : fn(move(f))
	{
	}
	void on_completion(unsigned) override
	{
		fn();
	}
};
wstring wide(const string &s)
{
	return pfc::stringcvt::string_os_from_utf8(s.c_str()).get_ptr();
}

enum
{
	groups = 5200,
	files,
	tracks,
	diff,
	query,
	kind,
	search,
	load,
	refresh,
	stop,
	assign,
	clearMatch,
	nextIssue,
	profile,
	scope,
	filter,
	accept,
	keep,
	edit,
	apply,
	removeTag,
	save,
	status,
	rule,
	ruleField,
	setRule,
	split,
	merge,
	more,
	open,
	ruleMenu,
	last
};
struct Candidate
{
	string id, name, detail;
};
class Dialog : public CDialogImpl<Dialog>
{
  public:
	enum
	{
		IDD = 5100
	};
	BEGIN_MSG_MAP_EX(Dialog)
	MSG_WM_INITDIALOG(init)
	MSG_WM_DESTROY(destroy)
	MSG_WM_SIZE(resize)
	MSG_WM_GETMINMAXINFO(minSize)
	MESSAGE_HANDLER_EX(WM_COMMAND, command)
	MESSAGE_HANDLER_EX(WM_NOTIFY, notify)
	END_MSG_MAP()
	void OnFinalMessage(HWND) override
	{
		delete this;
	}
	vector<Group> batch;
	fb2k::CCoreDarkModeHooks dark;
	shared_ptr<atomic_bool> alive = make_shared<atomic_bool>(true);
	shared_ptr<atomic_bool> cancel = make_shared<atomic_bool>(false);
	string server = root(), lastQuery;
	int lastKind = -1;
	struct Rule
	{
		string tag, spec;
		titleformat_object::ptr compiled;
	};
	vector<Rule> rules;
	void showRules()
	{
		CMenu menu;
		menu.CreatePopupMenu();
		int n = 0;
		for (auto &r : rules)
			menu.AppendMenu(MF_STRING, ++n, wide(r.tag + " = " + r.spec).c_str());
		menu.AppendMenu(MF_STRING, 10001, L"New rule");
		menu.AppendMenu(MF_STRING, 10002, L"Show variables");
		menu.AppendMenu(MF_STRING, 10003, L"Clear all rules");
		CRect rect;
		GetDlgItem(ruleMenu).GetWindowRect(&rect);
		int pick = menu.TrackPopupMenu(TPM_RETURNCMD | TPM_LEFTALIGN, rect.left, rect.bottom, m_hWnd);
		if (!pick)
			return;
		if (pick == 10002)
		{
			auto &f = current();
			string msg = "Original file tags (prefix original_) and release values (prefix mb_):";
			for (auto &[k, v] : f.old)
				msg += "\r\n%original_" + lower(k) + "%  =  " + join(v);
			if (f.match >= 0)
				for (auto &[k, v] : group().release->tracks[f.match].tags)
					msg += "\r\n%mb_" + lower(k) + "%  =  " + join(v);
			MessageBox(wide(msg).c_str(), L"Title formatting variables", MB_OK);
			return;
		}
		if (pick == 10003)
		{
			rules.clear();
			showDiff();
		}
		pfc::setWindowText(GetDlgItem(ruleField), pick <= n ? rules[pick - 1].tag.c_str() : "");
		pfc::setWindowText(GetDlgItem(rule), pick <= n ? rules[pick - 1].spec.c_str() : "");
	}
	int gi = 0, fi = 0, offset = 0;
	unsigned searchSeq = 0;
	bool drawing = false, saving = false;
	vector<Candidate> results;
	Values fields;
	Group &group()
	{
		return batch[gi];
	}
	File &current()
	{
		return group().files[fi];
	}
	string text(int id)
	{
		return pfc::getWindowText(GetDlgItem(id)).get_ptr();
	}
	void say(string msg)
	{
		pfc::setWindowText(GetDlgItem(status), msg.c_str());
	}
	int choice(int id)
	{
		return (int)SendDlgItemMessage(id, CB_GETCURSEL);
	}
	CListViewCtrl list(int id)
	{
		return CListViewCtrl(GetDlgItem(id));
	}
	int selected(int id)
	{
		return list(id).GetNextItem(-1, LVNI_SELECTED);
	}
	void selectRow(int id, int n)
	{
		auto l = list(id);
		if (n < 0)
		{
			l.SetItemState(-1, 0, LVIS_SELECTED | LVIS_FOCUSED);
			return;
		}
		l.SetItemState(n, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
		l.EnsureVisible(n, FALSE);
	}
	void row(int id, Values cells)
	{
		auto l = list(id);
		int i = l.InsertItem(l.GetItemCount(), wide(cells[0]).c_str());
		for (int k = 1; k < (int)cells.size(); ++k)
			l.SetItemText(i, k, wide(cells[k]).c_str());
	}
	void control(int id, LPCWSTR cls, LPCWSTR label, DWORD style)
	{
		HWND wnd = ::CreateWindowExW(0, cls, label, WS_CHILD | WS_VISIBLE | WS_TABSTOP | style, 0, 0, 1, 1, m_hWnd,
		                             (HMENU)(INT_PTR)id, core_api::get_my_instance(), nullptr);
		::SendMessage(wnd, WM_SETFONT, (WPARAM)GetFont(), TRUE);
	}
	void combo(int id, Values items)
	{
		control(id, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL);
		for (auto &x : items)
			SendDlgItemMessage(id, CB_ADDSTRING, 0, (LPARAM)wide(x).c_str());
		SendDlgItemMessage(id, CB_SETCURSEL, 0);
	}
	void table(int id, Values titles)
	{

		auto l = list(id);
		l.SetExtendedListViewStyle(LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP |
		                           (id == files ? LVS_EX_CHECKBOXES : 0));
		int i = 0;
		for (auto &x : titles)
			l.InsertColumn(i++, wide(x).c_str(), LVCFMT_LEFT, 100);
	}
	BOOL init(CWindow, LPARAM)
	{
		for (auto [id, label] : map<int, LPCWSTR>{{search, L"Search"},
		                                          {load, L"Load MBID / URL"},
		                                          {refresh, L"Refresh all"},
		                                          {stop, L"Stop"},
		                                          {assign, L"Match / swap"},
		                                          {clearMatch, L"Unmatch"},
		                                          {nextIssue, L"Next issue"},
		                                          {accept, L"Use proposed"},
		                                          {keep, L"Keep"},
		                                          {apply, L"Set value"},
		                                          {removeTag, L"Remove"},
		                                          {save, L"Save checked files..."},
		                                          {ruleMenu, L"Rules..."},
		                                          {setRule, L"Preview rule"},
		                                          {split, L"Split file"},
		                                          {merge, L"Move to group"},
		                                          {more, L"More"},
		                                          {open, L"Open release"}})
			control(id, L"BUTTON", label, BS_PUSHBUTTON);
		for (int id : {query, edit, rule, ruleField})
			control(id, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL);
		control(status, L"STATIC", L"", SS_LEFTNOWORDWRAP | SS_ENDELLIPSIS);
		combo(kind, {"Release", "Recording", "Raw release query", "Release group ID"});
		combo(profile, {"Standard tags", "IDs only", "Fill missing"});
		combo(scope, {"This file", "Entire release", "Whole batch"});
		combo(filter, {"Changes", "All tags", "Additions", "Replacements", "Removals"});
		for (int id : {groups, files, tracks, diff})
			control(id, WC_LISTVIEW, L"", LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_BORDER | LVS_NOSORTHEADER);
		// Dark mode replaces list windows. Configure columns on the replacements.
		dark.AddDialogWithControls(*this);
		table(groups, {"Release / cluster", "Ready"});
		table(files, {"Local file", "Match"});
		table(tracks, {"Release track / search result", "Length / edition"});
		table(diff, {"Field", "Existing", "Proposed", "Decision"});
		CEdit(GetDlgItem(query)).SetCueBannerText(L"Artist, title, barcode or release URL");
		CEdit(GetDlgItem(edit)).SetCueBannerText(L"Field value (separate values with | ) or destination group number");
		CEdit(GetDlgItem(ruleField)).SetCueBannerText(L"Target tag");
		CEdit(GetDlgItem(rule)).SetCueBannerText(L"Title formatting on proposed tags, e.g. $year(%date%)");
		modeless_dialog_manager::g_add(m_hWnd);
		CRect rc;
		GetClientRect(&rc);
		resize(0, rc.Size());
		CenterWindow();
		redraw();
		prefill();
		refreshAll();
		return TRUE;
	}
	void destroy()
	{
		*alive = false;
		*cancel = true;
		modeless_dialog_manager::g_remove(m_hWnd);
	}
	void minSize(LPMINMAXINFO m)
	{
		m->ptMinTrackSize.x = 820;
		m->ptMinTrackSize.y = 510;
	}
	void resize(UINT, CSize sz)
	{
		if (!GetDlgItem(groups) || sz.cx < 100)
			return;
		int w = sz.cx - 16, h = sz.cy - 16, y = 8, b = max(25, (int)sz.cy / 26), gap = 5;
		auto line = [&](vector<pair<int, int>> cells, int height) {
			int x = 8, total = 0;
			for (auto c : cells)
				total += c.second;
			for (auto [id, n] : cells)
			{
				int width = (w + gap) * n / total - gap;
				GetDlgItem(id).MoveWindow(x, y, width, id == kind || id == scope || id == profile || id == filter ? 260 : height);
				x += width + gap;
			}
			y += height + gap;
		};
		line({{refresh, 11}, {kind, 15}, {query, 34}, {search, 8}, {more, 6}, {load, 15}, {stop, 7}}, b);
		int freeH = h - 5 * b - 6 * gap;
		line({{groups, 26}, {files, 34}, {tracks, 40}}, freeH * 45 / 100);
		line({{split, 9}, {merge, 13}, {assign, 13}, {clearMatch, 10}, {nextIssue, 10}, {open, 12}, {profile, 13}, {filter, 13}},
		     b);
		line({{diff, 1}}, freeH - freeH * 45 / 100);
		line({{scope, 14}, {accept, 14}, {keep, 8}, {edit, 39}, {apply, 10}, {removeTag, 10}}, b);
		line({{ruleMenu, 11}, {ruleField, 18}, {rule, 56}, {setRule, 15}}, b);
		line({{status, 78}, {save, 22}}, b);
		for (int id : {groups, files, tracks, diff})
		{
			CRect r;
			list(id).GetClientRect(&r);
			int i = 0;
			for (int pct : id == diff ? vector<int>{22, 31, 31, 15} : vector<int>{68, 31})
				list(id).SetColumnWidth(i++, r.Width() * pct / 100);
		}
	}
	void prefill()
	{
		auto &f = current();
		string artist = f.value("ALBUM ARTIST");
		if (artist.empty())
			artist = f.value("ARTIST");
		auto title = f.value("ALBUM");
		if (title.empty())
		{
			title = f.value("TITLE");
			SendDlgItemMessage(kind, CB_SETCURSEL, 1);
		}
		else
			SendDlgItemMessage(kind, CB_SETCURSEL, 0);
		pfc::setWindowText(GetDlgItem(query), (artist + " " + title).c_str());
	}
	Tags proposal(Group &g, File &f)
	{
		Tags t;
		if (f.match < 0 || !g.release)
			return t;
		int mode = choice(profile);
		for (auto &[k, v] : g.release->tracks[f.match].tags)
		{
			string actual = key(f.old, k);
			string path = lower(f.name);
			if (path.size() >= 4 && (path.substr(path.size() - 4) == ".m4a" || path.substr(path.size() - 4) == ".mp3") &&
			    (k == "ARTISTSORT" || k == "ALBUMARTISTSORT") && !f.old.count(k))
				actual = k + "ORDER";
			if (mode == 1 && k.find("MUSICBRAINZ") != 0)
				continue;
			if (mode == 2 && f.old.count(actual))
				continue;
			if (k == recID && !f.hidden.empty() && !f.old.count(actual) && f.hidden == v.front())
				continue;
			t[actual] = v;
		}
		if (!rules.empty())
		{
			file_info_impl info;
			write(info, f.old);
			write(info, t);
			for (auto &[k, v] : f.old)
				write(info, {{"ORIGINAL_" + k, v}});
			for (auto &[k, v] : g.release->tracks[f.match].tags)
				write(info, {{"MB_" + k, v}});
			for (auto &r : rules)
			{
				pfc::string8 out;
				f.h->format_title_from_external_info(info, nullptr, out, r.compiled, nullptr);
				if (out.length() && strcmp(out.get_ptr(), "?"))
				{
					auto name = key(f.old, r.tag);
					t[name] = {out.get_ptr()};
					write(info, {{name, t[name]}});
				}
			}
		}
		return t;
	}
	Tags delta(Group &g, File &f)
	{
		auto t = proposal(g, f);
		if (f.match < 0)
			return {};
		for (auto &[k, v] : f.overrides)
			t[k] = v;
		for (auto i = t.begin(); i != t.end();)
		{
			auto old = f.old.find(i->first);
			if (f.keep.count(i->first) || (old == f.old.end() ? i->second.empty() : old->second == i->second))
				i = t.erase(i);
			else
				++i;
		}
		return t;
	}
	void showDiff()
	{
		auto l = list(diff);
		int prior = selected(diff);
		l.DeleteAllItems();
		fields.clear();
		auto &f = current();
		auto t = proposal(group(), f);
		int mode = choice(filter);
		if (f.match < 0)
		{
			pfc::setWindowText(GetDlgItem(edit), "");
			say("Select a release track and Match, or search for a release. " + group().status);
			return;
		}
		for (auto &[k, v] : f.overrides)
			t[k] = v;
		if (mode == 1)
			for (auto &[k, v] : f.old)
				t.emplace(k, v);
		for (auto &[k, v] : t)
		{
			Values old = f.old.count(k) ? f.old.at(k) : Values{};
			if (mode != 1 && (old == v || (mode == 2 && !old.empty()) || (mode == 3 && (old.empty() || v.empty())) ||
			                  (mode == 4 && !v.empty())))
				continue;
			fields.push_back(k);
			row(diff, {k, join(old), join(v),
			           f.keep.count(k)        ? "Keep"
			           : old == v             ? "Unchanged"
			           : v.empty()            ? "Remove"
			           : f.overrides.count(k) ? "Edited"
			           : old.empty()          ? "Add"
			                                  : "Replace"});
		}
		if (!fields.empty())
		{
			int index = min(max(prior, 0), (int)fields.size() - 1);
			selectRow(diff, index);
			pfc::setWindowText(GetDlgItem(edit), join(t[fields[index]]).c_str());
		}
		else
			pfc::setWindowText(GetDlgItem(edit), "");
		say(group().status + "   " + f.name + "   |   " + to_string(delta(group(), f).size()) + " changes" +
		    (f.hidden.empty() ? "" : "   |   UFID " + f.hidden));
	}
	void redraw()
	{
		drawing = true;
		for (int id : {groups, files, tracks})
			list(id).DeleteAllItems();
		int j = 0;
		for (auto &g : batch)
		{
			int n = 0;
			for (auto &f : g.files)
				n += f.match >= 0;
			row(groups, {to_string(++j) + ". " + g.name, to_string(n) + "/" + to_string(g.files.size())});
		}
		selectRow(groups, gi);
		auto &g = group();
		int i = 0;
		for (auto &f : g.files)
		{
			row(files, {f.name, f.why});
			list(files).SetCheckState(i++, f.checked);
		}
		selectRow(files, fi);
		if (!results.empty())
			for (auto &c : results)
				row(tracks, {c.name, c.detail});
		else if (g.release)
		{
			for (auto &x : g.release->tracks)
			{
				auto &t = x.tags;
				int sec = (int)x.seconds;
				row(tracks,
				    {get(t, "DISCNUMBER") + "." + get(t, "TRACKNUMBER") + "  " + get(t, "TITLE") + " - " + get(t, "ARTIST"),
				     to_string(sec / 60) + (sec % 60 < 10 ? ":0" : ":") + to_string(sec % 60)});
			}
			selectRow(tracks, current().match);
		}
		showDiff();
		drawing = false;
		GetDlgItem(assign).SetWindowText(results.empty() ? L"Match / swap" : L"Use edition");
	}

	// Each queued request owns its inputs. Only the main thread touches the dialog.
	unsigned serial = 0;
	vector<int> waiting;
	void runNext()
	{
		if (waiting.empty())
			return;
		int index = waiting.back();
		waiting.pop_back();
		fetchRelease(index, batch[index].id, true);
	}
	void fetchRelease(int index, string id, bool queued = false)
	{
		auto &g = batch[index];
		auto token = g.generation = ++serial;
		g.status = "Loading " + id;
		say(g.status);
		auto handles = make_shared<metadb_handle_list>();
		for (auto &f : g.files)
			handles->add_item(f.h);
		fb2k::splitTask([this, queued, index, id, token, handles, life = alive, stopFlag = cancel, site = server]() {
			shared_ptr<Release> r;
			string error;
			Values hidden;
			try
			{
				if (*stopFlag || !*life)
					return;
				r = make_shared<Release>(
				    parse(tag_lookup(site, "release/" + id + "?inc=recordings+artist-credits+release-groups+labels+isrcs", "")));
				for (size_t i = 0; i < handles->get_count(); ++i)
				{
					if (*stopFlag || !*life)
						return;
					string path = (*handles)[i]->get_path();
					hidden.push_back(lower(path).rfind(".mp3") == path.size() - 4 ? ufid::file_id(path.c_str()) : "");
				}
			}
			catch (const exception &e)
			{
				error = e.what();
				r.reset();
			}
			fb2k::inMainThread([this, queued, index, token, r, error, hidden, life, stopFlag]() {
				if (!*life || *stopFlag)
					return;
				if (queued)
					runNext();
				if (index >= (int)batch.size() || batch[index].generation != token)
					return;
				auto &b = batch[index];
				if (!r)
				{
					b.status = error;
					for (auto &file : b.files)
						if (file.match < 0)
							file.why = "Retry";
					redraw();
					say(b.name + " - " + error);
					log_line(b.name + " - " + error);
					return;
				}
				for (size_t i = 0; i < b.files.size(); ++i)
					b.files[i].hidden = hidden.at(i);
				b.release = r;
				b.name = r->name;
				b.id = r->id;
				b.status = "Loaded";
				match(b);
				if (index == gi)
					results.clear();
				redraw();
			});
		});
	}
	void halt()
	{
		waiting.clear();
		*cancel = true;
		cancel = make_shared<atomic_bool>(false);
		++searchSeq;
	}
	void refreshAll()
	{
		halt();
		int n = 0;
		for (int i = 0; i < (int)batch.size(); ++i)
			if (!batch[i].id.empty())
			{
				waiting.push_back(i);
				++n;
			}
		reverse(waiting.begin(), waiting.end());
		runNext();
		say(n ? "Refreshing " + to_string(n) + " release(s)..." : "Search by artist and title or paste a release MBID.");
	}
	void findReleases(bool append)
	{
		auto q = text(query);
		int mode = choice(kind);
		if (q.empty())
			return;
		if (mode == 3)
		{
			auto pos = q.find("/release-group/");
			if (pos != string::npos)
				q = q.substr(pos + 15, 36);
			if (!is_uuid(q.c_str()))
			{
				say("Enter a release group MBID.");
				return;
			}
			q = "rgid:" + q;
		}
		else if (mode != 2)
		{
			string escaped;
			for (char c : q)
			{
				if (strchr("+-!(){}[]^\"~*?:\\/&|", c))
					escaped += '\\';
				escaped += c;
			}
			q = escaped;
		}
		if (lastQuery != q || lastKind != mode)
			append = false;
		lastQuery = q;
		lastKind = mode;
		if (!append)
		{
			offset = 0;
			results.clear();
			redraw();
		}
		string path = string(mode == 1 ? "recording" : "release") + "?limit=25&offset=" + to_string(offset);
		auto seq = ++searchSeq;
		say("Searching MusicBrainz...");
		fb2k::splitTask([this, seq, q, path, mode, life = alive, site = server]() {
			vector<Candidate> found;
			string error;
			try
			{
				auto j = tag_lookup(site, path, q);
				auto add = [&](json &x, string artist) {
					string detail = str(x, "date") + " " + str(x, "country") + " " + str(x, "barcode");
					for (auto &m : x["media"])
						detail += " " + str(m, "format") + " (" + str(m, "track-count") + ")";
					for (auto &l : x["label-info"])
						detail += " " + str(l["label"], "name") + " " + str(l, "catalog-number");
					if (is_uuid(str(x, "id").c_str()))
						found.push_back(
						    {str(x, "id"), artist + " - " + str(x, "title") + " " + str(x, "disambiguation"), detail});
				};
				for (auto &x : j[mode == 1 ? "recordings" : "releases"])
				{
					Tags t;
					string artist = credit(x, t);
					if (mode == 1)
						for (auto &r : x["releases"])
							add(r, artist + " / " + str(x, "title"));
					else
						add(x, artist);
				}
			}
			catch (const exception &e)
			{
				error = e.what();
			}
			fb2k::inMainThread([this, life, seq, found, error]() {
				if (!*life || seq != searchSeq)
					return;
				if (!error.empty())
				{
					say(error);
					return;
				}
				offset += 25;
				set<string> seen;
				for (auto &c : results)
					seen.insert(c.id);
				for (auto &c : found)
					if (seen.insert(c.id).second)
						results.push_back(c);
				redraw();
				say(found.empty() ? "No further results." : "Choose an edition and click Use edition, or double-click.");
			});
		});
	}
	void decide(int action)
	{
		int n = selected(diff);
		if (n < 0 || n >= (int)fields.size())
			return;
		string k = fields[n];
		Values values;
		if (action == apply)
		{
			istringstream input(text(edit));
			string x;
			while (getline(input, x, '|'))
			{
				auto p = x.find_first_not_of(" ");
				if (p != string::npos)
					values.push_back(x.substr(p, x.find_last_not_of(" ") - p + 1));
			}
			if (values.empty())
			{
				say("Use Remove to clear a tag.");
				return;
			}
		}
		int level = choice(scope);
		if (level && MessageBox(L"Apply this field decision to every matched file in the selected scope?", L"Tag files",
		                        MB_YESNO) != IDYES)
			return;
		for (auto &g : batch)
			for (auto &f : g.files)
			{
				if (f.match < 0 || (!level && &f != &current()) || (level == 1 && &g != &group()))
					continue;
				f.keep.erase(k);
				f.overrides.erase(k);
				if (action == keep)
					f.keep.insert(k);
				else if (action != accept)
					f.overrides[k] = values;
			}
		showDiff();
	}
	void saveFiles()
	{
		// Some replacement list controls do not send an item-state notification for a checkbox.
		for (int i = 0; i < (int)group().files.size(); ++i)
			group().files[i].checked = list(files).GetCheckState(i) != 0;
		auto plan = make_shared<map<string, Patch>>();
		metadb_handle_list items;
		size_t changes = 0, skipped = 0;
		for (auto &g : batch)
			for (auto &f : g.files)
			{
				if (!f.checked)
					continue;
				string path = f.h->get_path();
				if (f.match < 0 || f.h->get_subsong_index() != 0 ||
				    foobar2000_io::filesystem::g_is_remote_or_unrecognized(path.c_str()))
				{
					log_line("Tagger skipped " + f.name +
					         (f.match < 0                ? " (unmatched)"
					          : f.h->get_subsong_index() ? " (subsong)"
					                                     : " (remote or unknown filesystem)"));
					++skipped;
					continue;
				}
				auto d = delta(g, f);
				if (d.empty())
					continue;
				Tags after = f.old;
				for (auto &[k, v] : d)
					after[k] = v;
				auto &t = g.release->tracks[f.match].tags;
				bool conflict = false;
				for (auto k : {albumID, trackID, recID, string("MUSICBRAINZ_RELEASEGROUPID")})
				{
					auto v = get(after, key(after, k));
					if (!v.empty() && lower(v) != get(t, k))
						conflict = true;
				}
				if (!f.hidden.empty() && f.hidden != get(t, recID))
					conflict = true;
				for (auto &[alias, canonical] :
				     map<string, string>{{"MUSICBRAINZ ALBUM ID", albumID},
				                         {"MUSICBRAINZ TRACK ID", recID},
				                         {"MUSICBRAINZ RELEASE TRACK ID", trackID},
				                         {"MUSICBRAINZ RELEASE GROUP ID", "MUSICBRAINZ_RELEASEGROUPID"}})
				{
					if (!get(after, alias).empty() && lower(get(after, alias)) != get(t, canonical))
						conflict = true;
				}
				if (conflict)
				{
					say("Conflicting MusicBrainz IDs or MP3 UFID in " + f.name + ". Review or uncheck it.");
					return;
				}
				plan->emplace(path, Patch{f.h, f.old, d, f.stats});
				items.add_item(f.h);
				changes += d.size();
			}
		if (plan->empty())
		{
			say("No checked changes. Unmatched, non-local and subsong files are skipped.");
			return;
		}
		string prompt = "Write " + to_string(changes) + " field changes to " + to_string(plan->size()) + " files?  " +
		                to_string(skipped) + " skipped.";
		if (MessageBox(wide(prompt).c_str(), L"Update file tags", MB_YESNO | MB_DEFBUTTON2) != IDYES)
			return;
		auto writer = file_info_filter::create([plan](trackRef h, t_filestats stats, file_info &info) {
			auto it = plan->find(h->get_path());
			if (it == plan->end())
				return false;
			auto &p = it->second;
			if (snapshot(info) != p.old)
			{
				log_line("Tagger skipped stale file: " + string(h->get_path()));
				return false;
			}
			// The updater already holds the file exclusively. A second open here
			// cannot distinguish a sharing violation from a missing UFID.
			string path = lower(h->get_path());
			if (path.size() >= 4 && path.substr(path.size() - 4) == ".mp3" && stats != p.stats)
			{
				log_line("Tagger skipped changed MP3: " + path);
				return false;
			}
			write(info, p.delta);
			return true;
		});
		saving = true;
		halt();
		EnableWindow(FALSE);
		auto done = fb2k::service_new<Done>([this, life = alive, plan]() {
			if (!*life)
				return;
			saving = false;
			EnableWindow(TRUE);
			int count = 0;
			for (auto &g : batch)
				for (auto &f : g.files)
				{
					auto it = plan->find(f.h->get_path());
					if (it == plan->end())
						continue;
					auto now = snapshot(f.h->get_info_ref()->info());
					bool ok = true;
					for (auto &[k, v] : it->second.delta)
					{
						auto actual = key(now, k);
						if ((now.count(actual) ? now.at(actual) : Values{}) != v)
						{
							log_line("Tagger verification failed: " + f.name + " / " + k);
							ok = false;
						}
					}
					if (ok)
					{
						++count;
						f.old = move(now);
						f.stats = f.h->get_filestats();
						f.reset();
						f.why = "Saved";
						f.checked = false;
					}
					else
					{
						f.why = "Check file";
						log_line("Tagger: stale, cancelled or failed: " + f.name);
					}
				}
			local_changed();
			redraw();
			say(to_string(count) + " verified, " + to_string(plan->size() - count) +
			    " skipped or failed. Reopen stale files before retrying.");
		});
		metadb_io_v2::get()->update_info_async(items, writer, core_api::get_main_window(), 0, done);
	}

	LRESULT notify(UINT, WPARAM, LPARAM lp)
	{
		auto *hdr = (NMHDR *)lp;
		int id = (int)hdr->idFrom;
		if (drawing || saving)
			return 0;
		if (hdr->code == NM_DBLCLK && id == tracks)
		{
			PostMessage(WM_COMMAND, assign);
			return 0;
		}
		if (hdr->code != LVN_ITEMCHANGED)
			return 0;
		auto *p = (NMLISTVIEW *)lp;
		int n = p->iItem;
		if (n < 0)
			return 0;
		if (id == files && n >= (int)group().files.size())
			return 0;
		if (id == files && (p->uChanged & LVIF_STATE) && ((p->uOldState ^ p->uNewState) & LVIS_STATEIMAGEMASK))
			group().files[n].checked = list(files).GetCheckState(n) != 0;
		if (!(p->uNewState & LVIS_SELECTED) || (p->uOldState & LVIS_SELECTED))
			return 0;
		if (id == groups && gi != n)
		{
			gi = n;
			fi = 0;
			++searchSeq;
			results.clear();
			prefill();
			PostMessage(WM_COMMAND, 5180);
		}
		else if (id == files)
		{
			fi = n;
			if (results.empty())
				selectRow(tracks, current().match);
			showDiff();
		}
		else if (id == diff && n < (int)fields.size())
		{
			auto k = fields[n];
			auto &f = current();
			auto t = proposal(group(), f);
			auto v = f.overrides.count(k) ? f.overrides[k] : t.count(k) ? t[k] : f.old.count(k) ? f.old.at(k) : Values{};
			pfc::setWindowText(GetDlgItem(edit), join(v).c_str());
		}
		return 0;
	}
	LRESULT command(UINT, WPARAM wp, LPARAM)
	{
		int id = LOWORD(wp);
		if (saving)
			return 0;
		if (id == IDCANCEL)
		{
			DestroyWindow();
			return 0;
		}
		if (id == 5180)
		{
			redraw();
			return 0;
		}
		if (HIWORD(wp) == CBN_SELCHANGE && (id == profile || id == filter))
		{
			showDiff();
			return 0;
		}
		if (HIWORD(wp) != BN_CLICKED)
			return 0;
		auto &g = group();
		auto &f = current();
		if (id == refresh)
		{
			if (MessageBox(L"Reload linked releases and reset their matches and field decisions?", L"Refresh", MB_YESNO) == IDYES)
				refreshAll();
		}
		else if (id == stop)
		{
			halt();
			results.clear();
			redraw();
			say("Stopped. Outstanding responses will be ignored.");
		}
		else if (id == search || id == more || id == IDOK)
			findReleases(id == more);
		else if (id == open)
		{
			int i = selected(tracks);
			auto rid = (!results.empty() && i >= 0) ? results[i].id : g.id;
			if (!rid.empty())
				open_entity("release", rid);
			else
				say("Choose a release first.");
		}
		else if (id == load || (id == assign && !results.empty()))
		{
			string rid = text(query);
			if (id == assign)
			{
				int i = selected(tracks);
				if (i < 0 || i >= (int)results.size())
					return 0;
				rid = results[i].id;
			}
			auto pos = rid.find("/release/");
			if (pos != string::npos)
				rid = rid.substr(pos + 9, 36);
			if (!is_uuid(rid.c_str()))
			{
				say("Paste a release MBID or release URL into the search field.");
				return 0;
			}
			if (g.release &&
			    MessageBox(L"Replace this edition and reset its matches and tag decisions?", L"Load release", MB_YESNO) != IDYES)
				return 0;
			waiting.erase(std::remove(waiting.begin(), waiting.end(), gi), waiting.end());
			++searchSeq;
			results.clear();
			redraw();
			fetchRelease(gi, lower(rid));
		}
		else if (id == assign || id == clearMatch)
		{
			int n = id == assign ? selected(tracks) : -1;
			if (id == assign && (!g.release || n < 0 || n >= (int)g.release->tracks.size()))
				return 0;
			if (n >= 0)
				for (auto &other : g.files)
					if (&other != &f && other.match == n)
					{
						if (MessageBox(L"This track is occupied. Swap assignments and clear both field decisions?", L"Match",
						               MB_YESNO) != IDYES)
							return 0;
						other.match = f.match;
						other.reset();
						other.why = other.match < 0 ? "Review" : "Manual";
					}
			f.match = n;
			f.reset();
			f.why = n < 0 ? "Review" : "Manual";
			redraw();
		}
		else if (id == nextIssue)
		{
			for (int i = 0; i <= (int)batch.size(); ++i)
			{
				int j = (gi + i) % batch.size();
				for (int k = i ? 0 : fi + 1; k < (int)batch[j].files.size(); ++k)
					if (batch[j].files[k].match < 0)
					{
						gi = j;
						fi = k;
						results.clear();
						++searchSeq;
						prefill();
						redraw();
						return 0;
					}
			}
			say("All files matched.");
		}
		else if (id == split || id == merge)
		{
			int to = id == split ? (int)batch.size() : atoi(text(edit).c_str()) - 1;
			if (to < 0 || to == gi || (id == merge && to >= (int)batch.size()) || (id == split && g.files.size() == 1))
			{
				say("For Move, enter another group number in the value box. Split needs at least two files.");
				return 0;
			}
			halt();
			auto moved = f;
			moved.match = -1;
			moved.reset();
			moved.why = "Review";
			g.files.erase(g.files.begin() + fi);
			if (id == split)
			{
				Group b;
				b.name = moved.name;
				batch.push_back(move(b));
			}
			batch[to].files.push_back(move(moved));
			if (batch[gi].files.empty())
			{
				batch.erase(batch.begin() + gi);
				if (to > gi)
					--to;
			}
			gi = to;
			fi = (int)group().files.size() - 1;
			results.clear();
			prefill();
			redraw();
		}
		else if (id == keep || id == accept || id == apply || id == removeTag)
			decide(id);
		else if (id == ruleMenu)
			showRules();
		else if (id == setRule)
		{
			auto spec = text(rule), k = text(ruleField);
			for (auto &c : k)
				c = (char)toupper((unsigned char)c);
			titleformat_object::ptr compiled;
			if (!spec.empty() && (k.empty() || k.find_first_of("=<>") != string::npos ||
			                      !titleformat_compiler::get()->compile(compiled, spec.c_str())))
			{
				say("Enter a valid destination tag and foobar2000 title formatting expression.");
				return 0;
			}
			auto found = find_if(rules.begin(), rules.end(), [&](const Rule &r) { return r.tag == k; });
			if (spec.empty())
			{
				if (found != rules.end())
					rules.erase(found);
			}
			else if (found != rules.end())
				*found = {k, spec, compiled};
			else
				rules.push_back({k, spec, compiled});
			showDiff();
		}
		else if (id == save)
			saveFiles();
		return 0;
	}
};
} // namespace lbz::mb::tagger
namespace lbz::mb
{
void tag_files(metadb_handle_list_cref items)
{
	using namespace tagger;
	auto dlg = std::make_unique<Dialog>();
	std::map<std::string, size_t> indices;
	std::set<std::pair<std::string, unsigned>> seen;
	for (size_t i = 0; i < items.get_count(); ++i)
	{
		auto h = items[i];
		std::string path = h->get_path();
		if (!seen.emplace(path, h->get_subsong_index()).second)
			continue;
		auto ref = h->get_info_ref();
		auto &info = ref->info();
		File f;
		f.h = h;
		f.old = snapshot(info);
		f.stats = h->get_filestats();
		f.seconds = info.get_length();
		auto slash = path.find_last_of("/\\");
		f.name = path.substr(slash + 1);
		auto id = f.value(albumID);
		if (!is_uuid(id.c_str()))
			id.clear();
		auto album = f.value("ALBUM"), artist = f.value("ALBUM ARTIST");
		auto name = album.empty() ? path.substr(0, slash) : artist.empty() ? album : artist + " - " + album;
		auto k = id.empty() ? "cluster:" + lower(name) : lower(id);
		if (!indices.count(k))
		{
			indices[k] = dlg->batch.size();
			Group g;
			g.name = name;
			g.id = lower(id);
			dlg->batch.push_back(std::move(g));
		}
		f.why = id.empty() ? "Lookup" : "Pending";
		dlg->batch[indices[k]].files.push_back(std::move(f));
	}
	if (!dlg->batch.empty() && dlg->Create(core_api::get_main_window()))
		dlg.release()->ShowWindow(SW_SHOW);
}
} // namespace lbz::mb
