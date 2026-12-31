#include "stdafx.h"
#include "musicbrainz.h"
#include "mb_list.h"
#include "foobar2000/SDK/coreDarkMode.h"
#include <foobar2000/helpers/window_placement_helper.h>
#include "../columns_ui-sdk/ui_extension.h" // submodule: v7+ has the 64-bit interface GUIDs
#include <algorithm>
#include <memory>
#include <thread>
#include <vector>

// The MusicBrainz collections panel: one dialog, hosted by a Default UI element and a Columns UI panel.
namespace lbz::mb
{
	namespace
	{
		enum filter_kind { filter_all, filter_local, filter_missing };

		std::wstring os(const std::string& s)
		{
			return std::wstring(pfc::stringcvt::string_os_from_utf8(s.c_str()).get_ptr());
		}

		std::wstring lower(std::wstring s)
		{
			if (!s.empty()) CharLowerBuffW(s.data(), (DWORD)s.size());
			return s;
		}

		// Text order as Explorer sorts it: case ignored, numbers by value.
		int compare_text(const std::wstring& a, const std::wstring& b)
		{
			return CompareStringW(LOCALE_USER_DEFAULT, NORM_IGNORECASE | SORT_DIGITSASNUMBERS, a.c_str(), (int)a.size(), b.c_str(), (int)b.size()) - CSTR_EQUAL;
		}

		// A column sort: none (server order), or a column ascending or descending.
		struct sort_t
		{
			int column = -1;
			bool down = false;

			static sort_t load(int64_t v)
			{
				sort_t s;
				if (v != 0)
				{
					s.column = (int)(v < 0 ? -v : v) - 1;
					s.down = v < 0;
				}
				return s;
			}
			int64_t save() const { return column < 0 ? 0 : (down ? -(column + 1) : column + 1); }

			// Clicking a column sorts ascending, then descending, then back to server order.
			void click(int c)
			{
				if (c != column)
				{
					column = c;
					down = false;
				}
				else if (!down) down = true;
				else column = -1;
			}
		};

		void show_sort(CListViewCtrl& list, const sort_t& s)
		{
			CHeaderCtrl header = list.GetHeader();
			if (!header) return;
			for (int i = 0; i < header.GetItemCount(); ++i)
			{
				HDITEM hd = {};
				hd.mask = HDI_FORMAT;
				header.GetItem(i, &hd);
				hd.fmt &= ~(HDF_SORTUP | HDF_SORTDOWN);
				if (i == s.column) hd.fmt |= s.down ? HDF_SORTDOWN : HDF_SORTUP;
				header.SetItem(i, &hd);
			}
			header.Invalidate(); // the dark mode header repaints only the item it was told about
		}

		// Sorts rows by a three-way comparison of their sources, keeping server order for ties.
		template <typename T, typename Compare>
		void sort_rows(std::vector<T>& rows, const sort_t& s, Compare compare)
		{
			if (s.column < 0) return;
			std::stable_sort(rows.begin(), rows.end(), [&](const T& a, const T& b)
				{
					const int r = compare(a, b);
					return s.down ? r > 0 : r < 0;
				});
		}

		class follow_dialog : public CDialogImpl<follow_dialog>
		{
		public:
			enum { IDD = IDD_MB_FOLLOW };
			std::string text;

			BEGIN_MSG_MAP_EX(follow_dialog)
				MSG_WM_INITDIALOG(OnInitDialog)
				COMMAND_ID_HANDLER_EX(IDOK, OnClose)
				COMMAND_ID_HANDLER_EX(IDCANCEL, OnClose)
			END_MSG_MAP()

		private:
			BOOL OnInitDialog(CWindow, LPARAM)
			{
				// The lists are replaced first, by the same control with the host's colors.
				for (int id : { IDC_MB_LIST_COLLECTIONS, IDC_MB_LIST_ITEMS }) replace_list_view(GetDlgItem(id));
				m_hooks.AddDialogWithControls(*this);
				return TRUE;
			}

			void OnClose(UINT, int id, CWindow)
			{
				if (id == IDOK) text = pfc::getWindowText(GetDlgItem(IDC_MB_FOLLOW_TEXT)).c_str();
				EndDialog(id);
			}

			fb2k::CCoreDarkModeHooks m_hooks;
		};

		// The panel's rows, built off the main thread.
		struct item_info
		{
			std::wstring title, artist, key;
			bool local = false;
		};
		struct coll_info
		{
			std::wstring name, owner, key;
			size_t local = 0;
			std::vector<item_info> items;
		};
		struct loaded
		{
			std::vector<collection> list;
			std::vector<coll_info> info;
		};

		class panel : public CDialogImpl<panel>
		{
		public:
			enum { IDD = IDD_MB_PANEL };

			BEGIN_MSG_MAP_EX(panel)
				MSG_WM_INITDIALOG(OnInitDialog)
				MSG_WM_DESTROY(OnDestroy)
				MSG_WM_SIZE(OnSize)
				MSG_WM_TIMER(OnTimer)
				MSG_WM_SHOWWINDOW(OnShowWindow)
				MSG_WM_CONTEXTMENU(OnContextMenu)
				MESSAGE_HANDLER_EX(WM_MB_CHANGED, OnChanged)
				MESSAGE_HANDLER_EX(WM_MB_SHOW_SORT, OnShowSort)
				MESSAGE_HANDLER_EX(WM_MB_LIST_COLOR, OnListColor)
				COMMAND_HANDLER_EX(IDC_MB_FILTER, BN_CLICKED, OnFilter)
				COMMAND_HANDLER_EX(IDC_MB_PANEL_PLAY, BN_CLICKED, OnPlay)
				COMMAND_HANDLER_EX(IDC_MB_PANEL_SYNC, BN_CLICKED, OnSync)
				COMMAND_HANDLER_EX(IDC_MB_PANEL_NEW, BN_CLICKED, OnNew)
				COMMAND_HANDLER_EX(IDC_MB_PANEL_FOLLOW, BN_CLICKED, OnFollow)
				COMMAND_HANDLER_EX(IDC_MB_SEARCH, EN_CHANGE, OnSearchChanged)
				NOTIFY_HANDLER_EX(IDC_MB_LIST_COLLECTIONS, LVN_COLUMNCLICK, OnColumnClick)
				NOTIFY_HANDLER_EX(IDC_MB_LIST_ITEMS, LVN_COLUMNCLICK, OnColumnClick)
				NOTIFY_HANDLER_EX(IDC_MB_LIST_COLLECTIONS, LVN_ITEMCHANGED, OnCollectionChanged)
				NOTIFY_HANDLER_EX(IDC_MB_LIST_COLLECTIONS, NM_DBLCLK, OnCollectionDblClk)
				NOTIFY_HANDLER_EX(IDC_MB_LIST_ITEMS, NM_DBLCLK, OnItemDblClk)
				NOTIFY_HANDLER_EX(IDC_MB_LIST_ITEMS, NM_CUSTOMDRAW, OnItemCustomDraw)
				NOTIFY_HANDLER_EX(IDC_MB_LIST_ITEMS, LVN_GETDISPINFOW, OnItemDispInfo)
			END_MSG_MAP()

		protected:
			// The host's colors and list font (Default UI); false / nullptr keep the system ones.
			virtual bool ui_color(int, COLORREF&) { return false; }
			virtual HFONT ui_list_font() { return nullptr; }

			// Applies the host's list font and repaints the lists in its colors.
			void apply_ui()
			{
				if (!m_hWnd) return;
				HFONT f = ui_list_font();
				for (CListViewCtrl* lv : { &m_collections, &m_items })
				{
					if (f) lv->SetFont(f);
					lv->Invalidate();
				}
			}

		private:
			LRESULT OnListColor(UINT, WPARAM index, LPARAM out)
			{
				COLORREF c;
				if (ui_color((int)index, c)) *reinterpret_cast<COLORREF*>(out) = c;
				return 0;
			}

			BOOL OnInitDialog(CWindow, LPARAM)
			{
				m_filter = GetDlgItem(IDC_MB_FILTER);
				int f = (int)prefs::panel_filter.get_value();
				set_filter(f >= filter_all && f <= filter_missing ? f : filter_all);

				// The dark mode hooks replace each list view with a control of their own (same ID),
				// so the lists are looked up only after them.
				m_hooks.AddDialogWithControls(*this);
				m_collections = GetDlgItem(IDC_MB_LIST_COLLECTIONS);
				m_items = GetDlgItem(IDC_MB_LIST_ITEMS);
				wchar_t cls[64] = {};
				::GetClassName(m_items, cls, (int)std::size(cls));
				m_native_items = _wcsicmp(cls, WC_LISTVIEW) == 0;
				for (CListViewCtrl* lv : { &m_collections, &m_items }) lv->SetExtendedListViewStyle(LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
				m_collections.InsertColumn(0, L"Collection", LVCFMT_LEFT, dlu(110));
				m_collections.InsertColumn(1, L"Type", LVCFMT_LEFT, dlu(40));
				m_collections.InsertColumn(2, L"Local", LVCFMT_RIGHT, dlu(44));
				m_collections.InsertColumn(3, L"Owner", LVCFMT_LEFT, dlu(60));
				m_items.InsertColumn(0, L"Title", LVCFMT_LEFT, dlu(120));
				m_items.InsertColumn(1, L"Artist", LVCFMT_LEFT, dlu(90));
				m_items.InsertColumn(2, L"Local", LVCFMT_LEFT, dlu(34));
				m_coll_sort = sort_t::load(prefs::panel_sort_collections.get_value());
				m_item_sort = sort_t::load(prefs::panel_sort_items.get_value());
				show_sort(m_collections, m_coll_sort);
				show_sort(m_items, m_item_sort);
				m_search = GetDlgItem(IDC_MB_SEARCH);
				m_search.SetCueBannerText(L"Search");

				CRect r;
				GetDlgItem(IDC_MB_PANEL_PLAY).GetWindowRect(&r);
				m_row = r.Height();
				apply_ui();
				register_view(m_hWnd);
				// Not now: foobar2000 is still building its UI and would wait for the panel to load.
				m_stale = true;
				SetTimer(1, 250);
				return FALSE;
			}

			void OnDestroy()
			{
				*m_alive = false;
				unregister_view(m_hWnd);
				KillTimer(1);
				KillTimer(2);
				KillTimer(3);
				KillTimer(4);
			}

			int dlu(int x)
			{
				CRect r(0, 0, x, 0);
				MapDialogRect(&r);
				return r.Width();
			}

			void OnSize(UINT, CSize size)
			{
				const int gap = dlu(2), w = size.cx, h = size.cy;
				const int bw = dlu(36);
				int x = gap;
				m_filter.MoveWindow(x, gap, dlu(72), m_row);
				x += dlu(72) + gap;
				for (int id : { IDC_MB_PANEL_PLAY, IDC_MB_PANEL_SYNC, IDC_MB_PANEL_NEW, IDC_MB_PANEL_FOLLOW })
				{
					GetDlgItem(id).MoveWindow(x, gap, bw, m_row);
					x += bw + gap;
				}
				CRect sr;
				m_search.GetWindowRect(&sr);
				const int sw = (std::max)(dlu(40), (std::min)(dlu(110), (w - x - gap) / 2));
				m_search.MoveWindow(x, gap + (m_row - sr.Height()) / 2, sw, sr.Height());
				x += sw + gap;
				GetDlgItem(IDC_MB_PANEL_STATUS).MoveWindow(x + gap, gap + (m_row - dlu(8)) / 2, (std::max)(0, w - x - 2 * gap), dlu(8) + 2);

				const int top = gap * 2 + m_row;
				const int lh = (std::max)(0, h - top - gap);
				if (w >= 480)
				{
					const int cw = (std::max)(0, (w - 3 * gap) * 2 / 5);
					m_collections.MoveWindow(gap, top, cw, lh);
					m_items.MoveWindow(gap * 2 + cw, top, (std::max)(0, w - cw - 3 * gap), lh);
				}
				else
				{
					const int ch = (std::max)(0, (lh - gap) * 2 / 5);
					m_collections.MoveWindow(gap, top, (std::max)(0, w - 2 * gap), ch);
					m_items.MoveWindow(gap, top + ch + gap, (std::max)(0, w - 2 * gap), (std::max)(0, lh - ch - gap));
				}
			}

			void OnShowWindow(BOOL show, UINT)
			{
				SetMsgHandled(FALSE);
				if (show && m_stale) SetTimer(1, 50);
			}

			LRESULT OnChanged(UINT, WPARAM, LPARAM)
			{
				SetTimer(1, 250);
				return 0;
			}

			void OnTimer(UINT_PTR id)
			{
				if (id == 3)
				{
					// Sync progress, until the sync is done (its end reloads the panel).
					if (!is_syncing()) { KillTimer(3); return; }
					const std::string p = sync_progress();
					pfc::setWindowText(GetDlgItem(IDC_MB_PANEL_STATUS), p.empty() ? "Syncing..." : ("Syncing " + p).c_str());
					return;
				}
				if (id == 4)
				{
					if (IsWindowVisible()) { KillTimer(4); SetTimer(1, 0); }
					return;
				}
				if (id != 1 && id != 2) return;
				KillTimer(id);
				if (id == 1)
				{
					// A hidden panel (a background tab, foobar2000 still starting) loads once shown.
					m_stale = true;
					// Showing a parent (the main window, a tab) tells the panel nothing: look every second.
					if (!IsWindowVisible()) { SetTimer(4, 1000); return; }
					KillTimer(4);
					m_stale = false;
					reload();
				}
				else
				{
					m_words.clear();
					const std::wstring text = lower(os(pfc::getWindowText(m_search).get_ptr()));
					for (size_t i = 0; i < text.size();)
					{
						const size_t end = (std::min)(text.find(L' ', i), text.size());
						if (end > i) m_words.push_back(text.substr(i, end - i));
						i = end + 1;
					}
					fill_collections();
					fill_items();
				}
			}

			// ---- data ----

			const collection* selected()
			{
				for (const auto& c : m_list) if (c.id == m_selected) return &c;
				return nullptr;
			}

			// Builds the rows on a worker thread (big collections take a while) and shows them when done;
			// a newer reload, or the panel closing, drops the result.
			void reload()
			{
				is_local("recording", ""); // starts a due Media Library index rebuild (main thread only)
				auto data = std::make_shared<loaded>();
				data->list = collections();
				const std::string me = user_name();
				const unsigned gen = ++m_gen;
				auto alive = m_alive;
				std::thread([this, data, me, gen, alive]()
					{
						const DWORD t0 = GetTickCount();
						for (const auto& c : data->list)
						{
							coll_info info;
							info.name = os(c.name);
							info.owner = os(c.owner.empty() ? me : c.owner);
							info.key = lower(info.name);
							info.items.reserve(c.items.size());
							for (const auto& i : c.items)
							{
								item_info ii;
								ii.local = is_local(c.type, i.mbid, i.group);
								ii.title = os(i.title.empty() ? i.mbid : i.title);
								ii.artist = os(i.artist);
								ii.key = lower(ii.title + L"\n" + ii.artist);
								info.local += ii.local;
								info.items.push_back(std::move(ii));
							}
							data->info.push_back(std::move(info));
						}
						const DWORD ms = GetTickCount() - t0;
						if (ms >= 200) log_line("Collections panel: rows built in " + std::to_string(ms) + " ms, in the background");
						fb2k::inMainThread([this, data, gen, alive]()
							{
								if (*alive && gen == m_gen) show_loaded(std::move(*data));
							});
					}).detach();
			}

			void show_loaded(loaded&& data)
			{
				const DWORD t0 = GetTickCount();
				m_list = std::move(data.list);
				m_info = std::move(data.info);
				m_items_info = nullptr;
				m_items_of.clear(); // the item indexes changed: keep no selection
				fill_collections();

				std::string status;
				if (!signed_in()) status = "Sign in: Preferences > Tools > BrainzLink > MusicBrainz";
				else if (is_syncing()) { status = "Syncing..."; SetTimer(3, 500); }
				else if (!has_synced()) status = "Not synced yet: click Sync";
				else status = user_name() + ": " + std::to_string(m_list.size()) + " collection(s)";
				pfc::setWindowText(GetDlgItem(IDC_MB_PANEL_STATUS), status.c_str());
				GetDlgItem(IDC_MB_PANEL_SYNC).EnableWindow(signed_in() && !is_syncing());
				fill_items();
				const DWORD ms = GetTickCount() - t0;
				if (ms >= 200) log_line("Collections panel: lists filled in " + std::to_string(ms) + " ms");
			}

			bool matches(const std::wstring& key) const
			{
				for (const auto& w : m_words)
					if (key.find(w) == std::wstring::npos) return false;
				return true;
			}

			// A collection shows when the search matches its name or any of its items.
			bool shows(size_t i) const
			{
				if (m_words.empty() || matches(m_info[i].key)) return true;
				for (const auto& it : m_info[i].items)
					if (matches(it.key)) return true;
				return false;
			}

			void fill_collections()
			{
				m_coll_rows.clear();
				for (size_t i = 0; i < m_list.size(); ++i)
					if (shows(i)) m_coll_rows.push_back(i);
				sort_rows(m_coll_rows, m_coll_sort, [this](size_t a, size_t b)
					{
						const auto &x = m_info[a], &y = m_info[b];
						switch (m_coll_sort.column)
						{
						case 0: return compare_text(x.name, y.name);
						case 1: return m_list[a].type.compare(m_list[b].type);
						case 3: return compare_text(x.owner, y.owner);
						default:
							if (x.local != y.local) return x.local < y.local ? -1 : 1;
							return x.items.size() < y.items.size() ? -1 : x.items.size() > y.items.size() ? 1 : 0;
						}
					});

				m_filling = true;
				m_collections.SetRedraw(FALSE);
				m_collections.DeleteAllItems();
				int sel = -1;
				for (size_t row = 0; row < m_coll_rows.size(); ++row)
				{
					const size_t i = m_coll_rows[row];
					const auto& c = m_list[i];
					m_collections.InsertItem((int)row, m_info[i].name.c_str());
					m_collections.SetItemText((int)row, 1, c.type == "release" ? L"Releases" : L"Recordings");
					m_collections.SetItemText((int)row, 2, os(std::to_string(m_info[i].local) + " / " + std::to_string(c.items.size())).c_str());
					m_collections.SetItemText((int)row, 3, m_info[i].owner.c_str());
					if (c.id == m_selected) sel = (int)row;
				}
				if (sel < 0 && !m_coll_rows.empty()) sel = 0;
				m_selected = sel >= 0 ? m_list[m_coll_rows[sel]].id : "";
				if (sel >= 0) m_collections.SelectItem(sel);
				m_collections.SetRedraw(TRUE);
				m_collections.Invalidate(); // turning redraw back on doesn't repaint
				m_filling = false;
			}

			void fill_items()
			{
				const collection* c = selected();
				// Keep the selected items selected when the same collection is refilled.
				std::vector<bool> was_selected;
				if (c && c->id == m_items_of)
				{
					was_selected.resize(c->items.size());
					for (int i = m_items.GetNextItem(-1, LVNI_SELECTED); i >= 0; i = m_items.GetNextItem(i, LVNI_SELECTED))
						if ((size_t)i < m_rows.size() && m_rows[i].index < was_selected.size()) was_selected[m_rows[i].index] = true;
				}
				m_items_of = c ? c->id : "";

				m_rows.clear();
				bool any_local = false;
				const coll_info* info = nullptr;
				if (c)
				{
					info = &m_info[c - m_list.data()];
					const int f = m_filter_kind;
					// Searching for the collection's name lists all of it.
					const bool all = m_words.empty() || matches(info->key);
					for (size_t i = 0; i < info->items.size(); ++i)
					{
						const auto& it = info->items[i];
						any_local |= it.local;
						if ((f == filter_local && !it.local) || (f == filter_missing && it.local)) continue;
						if (!all && !matches(it.key)) continue;
						m_rows.push_back({ i, it.local });
					}
					sort_rows(m_rows, m_item_sort, [this, info](const row_t& a, const row_t& b)
						{
							const auto &x = info->items[a.index], &y = info->items[b.index];
							switch (m_item_sort.column)
							{
							case 0: return compare_text(x.title, y.title);
							case 1: return compare_text(x.artist, y.artist);
							default: return x.local == y.local ? 0 : x.local ? -1 : 1;
							}
						});
				}

				m_items.SetRedraw(FALSE);
				// A virtual list: rows are asked for (OnItemDispInfo) only when shown.
				m_items_info = info;
				m_items.SetItemState(-1, 0, LVIS_SELECTED);
				m_items.SetItemCount(0); // drops what the list shows, even when the count stays the same
				m_items.SetItemCount((int)m_rows.size());
				for (size_t row = 0; row < m_rows.size(); ++row)
					if (m_rows[row].index < was_selected.size() && was_selected[m_rows[row].index]) m_items.SetItemState((int)row, LVIS_SELECTED, LVIS_SELECTED);
				m_items.SetRedraw(TRUE);
				m_items.Invalidate();
				GetDlgItem(IDC_MB_PANEL_PLAY).EnableWindow(any_local);
			}

			// ---- actions ----

			static const wchar_t* filter_name(int f) { return f == filter_local ? L"Available locally" : f == filter_missing ? L"Missing" : L"All"; }

			void set_filter(int f)
			{
				m_filter_kind = f;
				m_filter.SetWindowText((std::wstring(filter_name(f)) + L" \u25BE").c_str());
			}

			// A button like the others, with the choices in a menu under it.
			void OnFilter(UINT, int, CWindow)
			{
				CMenu menu;
				menu.CreatePopupMenu();
				for (int f : { filter_all, filter_local, filter_missing })
					menu.AppendMenu(MF_STRING | (f == m_filter_kind ? MF_CHECKED : 0), f + 1, filter_name(f));
				CRect r;
				m_filter.GetWindowRect(&r);
				const int cmd = menu.TrackPopupMenu(TPM_RETURNCMD | TPM_NONOTIFY | TPM_LEFTALIGN | TPM_TOPALIGN, r.left, r.bottom, m_hWnd);
				if (cmd <= 0 || cmd - 1 == m_filter_kind) return;
				set_filter(cmd - 1);
				prefs::panel_filter = m_filter_kind;
				fill_items();
			}

			void play(bool start)
			{
				if (const collection* c = selected()) fill_playlist(*c, start);
			}

			void OnPlay(UINT, int, CWindow) { play(true); }
			void OnSync(UINT, int, CWindow) { sync(true); }
			void OnNew(UINT, int, CWindow) { create_collection(); }

			void OnFollow(UINT, int, CWindow)
			{
				follow_dialog dlg;
				if (dlg.DoModal(m_hWnd) != IDOK) return;
				if (!follow_collection(dlg.text)) popup("No collection MBID in \"" + dlg.text + "\". Paste a link such as https://musicbrainz.org/collection/<MBID>.", "collection");
			}

			LRESULT OnCollectionChanged(LPNMHDR hdr)
			{
				auto nm = reinterpret_cast<NMLISTVIEW*>(hdr);
				if (m_filling || !(nm->uChanged & LVIF_STATE) || !(nm->uNewState & LVIS_SELECTED)) return 0;
				if (nm->iItem >= 0 && (size_t)nm->iItem < m_coll_rows.size())
				{
					// A right-click or a click on the collection already shown selects it again: nothing to refill.
					const std::string& id = m_list[m_coll_rows[nm->iItem]].id;
					if (id == m_selected && id == m_items_of) return 0;
					m_selected = id;
					fill_items();
				}
				return 0;
			}

			void OnSearchChanged(UINT, int, CWindow)
			{
				SetTimer(2, 200);
			}

			// Sort arrows go on after the header click is done, so the list can't leave one of its own.
			static constexpr UINT WM_MB_SHOW_SORT = WM_APP + 0x4d44;

			LRESULT OnShowSort(UINT, WPARAM, LPARAM)
			{
				show_sort(m_collections, m_coll_sort);
				show_sort(m_items, m_item_sort);
				return 0;
			}

			LRESULT OnColumnClick(LPNMHDR hdr)
			{
				PostMessage(WM_MB_SHOW_SORT);
				auto nm = reinterpret_cast<NMLISTVIEW*>(hdr);
				if (hdr->idFrom == IDC_MB_LIST_ITEMS)
				{
					m_item_sort.click(nm->iSubItem);
					prefs::panel_sort_items = m_item_sort.save();
					fill_items();
				}
				else
				{
					m_coll_sort.click(nm->iSubItem);
					prefs::panel_sort_collections = m_coll_sort.save();
					fill_collections();
				}
				return 0;
			}

			LRESULT OnCollectionDblClk(LPNMHDR hdr)
			{
				auto nm = reinterpret_cast<NMITEMACTIVATE*>(hdr);
				if (nm->iItem >= 0) play(true);
				return 0;
			}

			LRESULT OnItemDblClk(LPNMHDR hdr)
			{
				auto nm = reinterpret_cast<NMITEMACTIVATE*>(hdr);
				activate_item(nm->iItem);
				return 0;
			}

			void activate_item(int row)
			{
				const collection* c = selected();
				if (!c || row < 0 || (size_t)row >= m_rows.size()) return;
				const auto& it = c->items[m_rows[row].index];
				if (m_rows[row].local) fill_playlist(*c, true, it.mbid);
				else open_entity(c->type.c_str(), it.mbid);
			}

			LRESULT OnItemDispInfo(LPNMHDR hdr)
			{
				auto di = reinterpret_cast<NMLVDISPINFOW*>(hdr);
				const size_t row = (size_t)di->item.iItem;
				if (!(di->item.mask & LVIF_TEXT) || !m_items_info || row >= m_rows.size() || !di->item.pszText || di->item.cchTextMax <= 0) return 0;
				const auto& it = m_items_info->items[m_rows[row].index];
				const wchar_t* text = di->item.iSubItem == 0 ? it.title.c_str() : di->item.iSubItem == 1 ? it.artist.c_str() : it.local ? L"Yes" : L"Missing";
				wcsncpy_s(di->item.pszText, di->item.cchTextMax, text, _TRUNCATE);
				return 0;
			}

			LRESULT OnItemCustomDraw(LPNMHDR hdr)
			{
				auto cd = reinterpret_cast<NMLVCUSTOMDRAW*>(hdr);
				switch (cd->nmcd.dwDrawStage)
				{
				// The dark mode replacement sends a plain NMCUSTOMDRAW, without clrText: grey only the native list.
				case CDDS_PREPAINT: return m_native_items ? CDRF_NOTIFYITEMDRAW : CDRF_DODEFAULT;
				case CDDS_ITEMPREPAINT:
				{
					size_t row = (size_t)cd->nmcd.dwItemSpec;
					if (row < m_rows.size() && !m_rows[row].local) cd->clrText = GetSysColor(COLOR_GRAYTEXT);
					return CDRF_DODEFAULT;
				}
				default: return CDRF_DODEFAULT;
				}
			}

			std::vector<std::string> selected_item_mbids()
			{
				std::vector<std::string> out;
				const collection* c = selected();
				if (!c) return out;
				for (int i = m_items.GetNextItem(-1, LVNI_SELECTED); i >= 0; i = m_items.GetNextItem(i, LVNI_SELECTED))
					if ((size_t)i < m_rows.size()) out.push_back(c->items[m_rows[i].index].mbid);
				return out;
			}

			void OnContextMenu(CWindow wnd, CPoint pt)
			{
				const collection* c = selected();
				if (!c || (wnd != m_collections && wnd != m_items))
				{
					SetMsgHandled(FALSE);
					return;
				}
				if (pt.x == -1 && pt.y == -1)
				{
					CRect r;
					wnd.GetWindowRect(&r);
					pt = r.TopLeft();
				}
				enum { cmd_play = 1, cmd_send, cmd_open, cmd_sync, cmd_sync_new, cmd_delete, cmd_follow, cmd_unfollow, cmd_item_play, cmd_item_open, cmd_item_remove };
				HMENU hmenu = CreatePopupMenu();
				auto append = [hmenu](UINT flags, UINT_PTR id, const wchar_t* text) { AppendMenuW(hmenu, flags, id, text); };
				const UINT has_local = GetDlgItem(IDC_MB_PANEL_PLAY).IsWindowEnabled() ? 0 : MF_GRAYED;
				if (wnd == m_collections)
				{
					append(MF_STRING | has_local, cmd_play, L"Play");
					append(MF_STRING | has_local, cmd_send, L"Send to playlist");
					append(MF_SEPARATOR, 0, nullptr);
					append(MF_STRING, cmd_open, L"Open on MusicBrainz");
					append(MF_STRING | (signed_in() && !is_syncing() ? 0 : MF_GRAYED), cmd_sync, L"Sync");
					append(MF_STRING | (signed_in() && !is_syncing() ? 0 : MF_GRAYED), cmd_sync_new, L"Sync new collections");
					const collection* sel = selected();
					append(MF_STRING | (sel && sel->owner.empty() ? 0 : MF_GRAYED), cmd_delete, L"Delete...");
					append(MF_SEPARATOR, 0, nullptr);
					append(MF_STRING, cmd_follow, L"Follow public collection...");
					append(MF_STRING | (sel && !sel->owner.empty() ? 0 : MF_GRAYED), cmd_unfollow, L"Unfollow");
				}
				else
				{
					int row = m_items.GetNextItem(-1, LVNI_SELECTED);
					if (row < 0) { DestroyMenu(hmenu); return; }
					const bool local = (size_t)row < m_rows.size() && m_rows[row].local;
					append(MF_STRING | (local ? 0 : MF_GRAYED), cmd_item_play, L"Play");
					append(MF_STRING, cmd_item_open, L"Open on MusicBrainz");
					append(MF_SEPARATOR, 0, nullptr);
					const collection* sel = selected();
					append(MF_STRING | (sel && sel->owner.empty() ? 0 : MF_GRAYED), cmd_item_remove, L"Remove from collection");
				}
				const int cmd = (int)TrackPopupMenu(hmenu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0, m_hWnd, nullptr);
				DestroyMenu(hmenu);
				if (cmd == cmd_follow) { OnFollow(0, 0, {}); return; }
				c = selected();
				if (!c) return;
				const std::string id = c->id, type = c->type;
				switch (cmd)
				{
				case cmd_play: play(true); break;
				case cmd_send: play(false); break;
				case cmd_open: open_entity("collection", id); break;
				case cmd_sync: sync(true, false, id); break;
				case cmd_sync_new: sync(true, true); break;
				case cmd_delete: delete_collection(id); break;
				case cmd_unfollow: unfollow_collection(id); break;
				case cmd_item_play: activate_item(m_items.GetNextItem(-1, LVNI_SELECTED)); break;
				case cmd_item_open:
				{
					auto mbids = selected_item_mbids();
					for (size_t i = 0; i < mbids.size() && i < 10; ++i) open_entity(type.c_str(), mbids[i]);
					break;
				}
				case cmd_item_remove:
				{
					auto mbids = selected_item_mbids();
					if (!mbids.empty()) remove_from(id, mbids);
					break;
				}
				default: break;
				}
			}

			struct row_t
			{
				size_t index;
				bool local;
			};

			// What the lists show of each collection and item, and the lowercase text the search looks in.


			CButton m_filter;
			int m_filter_kind = filter_all;
			CEdit m_search;
			CListViewCtrl m_collections, m_items;
			std::vector<collection> m_list;
			std::vector<coll_info> m_info;        // parallel to m_list
			std::vector<size_t> m_coll_rows;      // collection list row -> m_list index
			std::vector<row_t> m_rows;            // item list row -> item
			const coll_info* m_items_info = nullptr; // what m_rows index into
			std::vector<std::wstring> m_words;    // the search, lowercase
			sort_t m_coll_sort, m_item_sort;
			std::string m_selected, m_items_of;
			bool m_filling = false, m_native_items = true, m_stale = false;
			unsigned m_gen = 0;                   // reloads started
			std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
			int m_row = 20;
			fb2k::CCoreDarkModeHooks m_hooks;
		};

		static constexpr const char* panel_name = "MusicBrainz collections";
		static constexpr const char* panel_description = "Your MusicBrainz recording and release collections, with what is available in the Media Library.";

		// ---- Default UI ----

		class dui_panel : public panel, public ui_element_instance
		{
		public:
			dui_panel(ui_element_config::ptr, ui_element_instance_callback::ptr callback) : m_callback(callback) {}

			void initialize_window(HWND parent) { Create(parent); }
			void set_configuration(ui_element_config::ptr) override {}
			ui_element_config::ptr get_configuration() override { return g_get_default_configuration(); }

			static GUID g_get_guid() { return guids::dui_element; }
			static GUID g_get_subclass() { return ui_element_subclass_utility; }
			static void g_get_name(pfc::string_base& out) { out = panel_name; }
			static ui_element_config::ptr g_get_default_configuration() { return ui_element_config::g_create_empty(g_get_guid()); }
			static const char* g_get_description() { return panel_description; }

			void notify(const GUID& what, t_size, const void*, t_size) override
			{
				if (what == ui_element_notify_colors_changed || what == ui_element_notify_font_changed) apply_ui();
			}

		protected:
			bool ui_color(int index, COLORREF& out) override
			{
				// Only the colors Default UI has; the rest stay the list's own (dark or light).
				const GUID what = ui_color_from_sys_color_index(index);
				t_ui_color c = 0;
				if (what == pfc::guid_null || !m_callback->query_color(what, c)) return false;
				out = c;
				return true;
			}

			HFONT ui_list_font() override { return m_callback->query_font_ex(ui_font_lists); }

		private:
			ui_element_instance_callback::ptr m_callback;
		};

		static service_factory_single_t<ui_element_impl<dui_panel>> g_dui_panel;

		// ---- Own window (Playback > MusicBrainz > Collections) ----

		cfg_window_placement window_placement({ 0x8c2d5e71, 0x4a93, 0x4f1b, { 0xa6, 0x0e, 0x37, 0xd9, 0x52, 0xb8, 0x1c, 0x64 } });

		// In its own window the panel takes the Default UI colors from foobar2000's UI settings.
		class window_panel : public panel
		{
		protected:
			bool ui_color(int index, COLORREF& out) override
			{
				const GUID what = ui_color_from_sys_color_index(index);
				t_ui_color c = 0;
				if (what == pfc::guid_null || !ui_config_manager::get()->query_color(what, c)) return false;
				out = c;
				return true;
			}
		};

		class panel_window : public CWindowImpl<panel_window, CWindow, CFrameWinTraits>
		{
		public:
			DECLARE_WND_CLASS_EX(L"BrainzLinkCollections", CS_HREDRAW | CS_VREDRAW, COLOR_WINDOW)

			BEGIN_MSG_MAP_EX(panel_window)
				MSG_WM_CREATE(OnCreate)
				MSG_WM_SIZE(OnSize)
				MSG_WM_SETFOCUS(OnSetFocus)
				MSG_WM_DESTROY(OnDestroy)
			END_MSG_MAP()

			static panel_window* g_instance;

		private:
			int OnCreate(LPCREATESTRUCT)
			{
				m_hooks.AddDialog(*this);
				if (!m_panel.Create(m_hWnd)) return -1;
				m_panel.ShowWindow(SW_SHOWNORMAL);
				return 0;
			}

			void OnSize(UINT, CSize size)
			{
				if (m_panel.m_hWnd) m_panel.MoveWindow(0, 0, size.cx, size.cy);
			}

			void OnSetFocus(CWindow) { if (m_panel.m_hWnd) m_panel.SetFocus(); }

			void OnDestroy() { window_placement.read_from_window(m_hWnd); }

			void OnFinalMessage(HWND) override
			{
				g_instance = nullptr;
				delete this;
			}

			window_panel m_panel;
			fb2k::CCoreDarkModeHooks m_hooks;
		};

		panel_window* panel_window::g_instance = nullptr;

		// ---- Columns UI ----

		class cui_panel : public uie::window
		{
		public:
			const GUID& get_extension_guid() const override { return guids::cui_window; }
			void get_name(pfc::string_base& out) const override { out = panel_name; }
			void get_category(pfc::string_base& out) const override { out = "Panels"; }
			bool get_description(pfc::string_base& out) const override
			{
				out = panel_description;
				return true;
			}
			unsigned get_type() const override { return uie::type_panel; }
			bool is_available(const uie::window_host_ptr&) const override { return true; }

			HWND create_or_transfer_window(HWND parent, const uie::window_host_ptr& host, const ui_helpers::window_position_t& pos) override
			{
				if (m_panel && m_panel->m_hWnd)
				{
					m_panel->SetParent(parent);
				}
				else
				{
					m_panel = std::make_unique<panel>();
					if (!m_panel->Create(parent))
					{
						m_panel.reset();
						return nullptr;
					}
				}
				m_host = host;
				m_panel->SetWindowPos(nullptr, pos.x, pos.y, pos.cx, pos.cy, SWP_NOZORDER);
				m_panel->ShowWindow(SW_SHOWNORMAL);
				return m_panel->m_hWnd;
			}

			void destroy_window() override
			{
				if (m_panel && m_panel->m_hWnd) m_panel->DestroyWindow();
				m_panel.reset();
				m_host.release();
			}

			HWND get_wnd() const override { return m_panel ? m_panel->m_hWnd : nullptr; }

		private:
			std::unique_ptr<panel> m_panel;
			uie::window_host_ptr m_host;
		};

		static uie::window_factory<cui_panel> g_cui_panel;

		// Whether Columns UI can see the panel: its interface GUIDs differ between SDK versions.
		FB2K_ON_INIT_STAGE([]()
			{
				size_t count = 0;
				bool found = false;
				uie::window_ptr w;
				for (service_enum_t<uie::window> e; e.next(w);)
				{
					++count;
					if (w->get_extension_guid() == guids::cui_window) found = true;
				}
				log_line("Columns UI panel " + std::string(found ? "registered" : "not registered") + " (" + std::to_string(count) + " Columns UI window(s) under the same interface)");
			}, init_stages::after_ui_init);
	}

	void show_collections_window()
	{
		if (auto w = panel_window::g_instance)
		{
			if (w->IsIconic()) w->ShowWindow(SW_RESTORE);
			::SetForegroundWindow(*w);
			return;
		}
		auto w = new panel_window();
		CRect r(0, 0, 900, 500);
		if (!w->Create(core_api::get_main_window(), r, L"MusicBrainz collections", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN))
		{
			delete w;
			return;
		}
		panel_window::g_instance = w;
		w->CenterWindow(core_api::get_main_window());
		window_placement.apply_to_window(*w, true);
		w->ShowWindow(SW_SHOWNORMAL);
	}
}
