#include "stdafx.h"
#include "musicbrainz.h"
#include "foobar2000/SDK/coreDarkMode.h"
#include "../columns_ui-sdk/ui_extension.h" // submodule: v7+ has the 64-bit interface GUIDs
#include <memory>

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

		class panel : public CDialogImpl<panel>
		{
		public:
			enum { IDD = IDD_MB_PANEL };

			BEGIN_MSG_MAP_EX(panel)
				MSG_WM_INITDIALOG(OnInitDialog)
				MSG_WM_DESTROY(OnDestroy)
				MSG_WM_SIZE(OnSize)
				MSG_WM_TIMER(OnTimer)
				MSG_WM_CONTEXTMENU(OnContextMenu)
				MESSAGE_HANDLER_EX(WM_MB_CHANGED, OnChanged)
				COMMAND_HANDLER_EX(IDC_MB_FILTER, CBN_SELCHANGE, OnFilter)
				COMMAND_HANDLER_EX(IDC_MB_PANEL_PLAY, BN_CLICKED, OnPlay)
				COMMAND_HANDLER_EX(IDC_MB_PANEL_SYNC, BN_CLICKED, OnSync)
				COMMAND_HANDLER_EX(IDC_MB_PANEL_NEW, BN_CLICKED, OnNew)
				NOTIFY_HANDLER_EX(IDC_MB_LIST_COLLECTIONS, LVN_ITEMCHANGED, OnCollectionChanged)
				NOTIFY_HANDLER_EX(IDC_MB_LIST_COLLECTIONS, NM_DBLCLK, OnCollectionDblClk)
				NOTIFY_HANDLER_EX(IDC_MB_LIST_ITEMS, NM_DBLCLK, OnItemDblClk)
				NOTIFY_HANDLER_EX(IDC_MB_LIST_ITEMS, NM_CUSTOMDRAW, OnItemCustomDraw)
			END_MSG_MAP()

		private:
			BOOL OnInitDialog(CWindow, LPARAM)
			{
				m_filter = GetDlgItem(IDC_MB_FILTER);
				for (const wchar_t* s : { L"All", L"Available locally", L"Missing" }) m_filter.AddString(s);
				int f = (int)prefs::panel_filter.get_value();
				m_filter.SetCurSel(f >= filter_all && f <= filter_missing ? f : filter_all);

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
				m_items.InsertColumn(0, L"Title", LVCFMT_LEFT, dlu(120));
				m_items.InsertColumn(1, L"Artist", LVCFMT_LEFT, dlu(90));
				m_items.InsertColumn(2, L"Local", LVCFMT_LEFT, dlu(34));

				CRect r;
				GetDlgItem(IDC_MB_PANEL_PLAY).GetWindowRect(&r);
				m_row = r.Height();
				register_view(m_hWnd);
				reload();
				return FALSE;
			}

			void OnDestroy()
			{
				unregister_view(m_hWnd);
				KillTimer(1);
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
				CRect fr;
				m_filter.GetWindowRect(&fr);
				m_filter.MoveWindow(x, gap, dlu(80), fr.Height());
				x += dlu(80) + gap;
				for (int id : { IDC_MB_PANEL_PLAY, IDC_MB_PANEL_SYNC, IDC_MB_PANEL_NEW })
				{
					GetDlgItem(id).MoveWindow(x, gap, bw, m_row);
					x += bw + gap;
				}
				GetDlgItem(IDC_MB_PANEL_STATUS).MoveWindow(x + gap, gap + (m_row - dlu(8)) / 2, (std::max)(0, w - x - 2 * gap), dlu(8) + 2);

				const int top = gap * 2 + (std::max)(m_row, (int)fr.Height());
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

			LRESULT OnChanged(UINT, WPARAM, LPARAM)
			{
				SetTimer(1, 250);
				return 0;
			}

			void OnTimer(UINT_PTR id)
			{
				if (id != 1) return;
				KillTimer(1);
				reload();
			}

			// ---- data ----

			const collection* selected()
			{
				for (const auto& c : m_list) if (c.id == m_selected) return &c;
				return nullptr;
			}

			void reload()
			{
				m_list = collections();
				m_local.clear();
				for (const auto& c : m_list)
				{
					size_t n = 0;
					for (const auto& i : c.items) if (is_local(c.type, i.mbid)) ++n;
					m_local.push_back(n);
				}

				m_filling = true;
				m_collections.SetRedraw(FALSE);
				m_collections.DeleteAllItems();
				int sel = -1;
				for (size_t i = 0; i < m_list.size(); ++i)
				{
					const auto& c = m_list[i];
					int row = m_collections.InsertItem((int)i, os(c.name).c_str());
					m_collections.SetItemText(row, 1, c.type == "release" ? L"Releases" : L"Recordings");
					m_collections.SetItemText(row, 2, os(std::to_string(m_local[i]) + " / " + std::to_string(c.items.size())).c_str());
					if (c.id == m_selected) sel = row;
				}
				if (sel < 0 && !m_list.empty()) sel = 0;
				m_selected = sel >= 0 ? m_list[sel].id : "";
				if (sel >= 0) m_collections.SelectItem(sel);
				m_collections.SetRedraw(TRUE);
				m_collections.Invalidate(); // turning redraw back on doesn't repaint
				m_filling = false;

				std::string status;
				if (!signed_in()) status = "Sign in: Preferences > Tools > BrainzLink > MusicBrainz";
				else if (is_syncing()) status = "Syncing...";
				else if (!has_synced()) status = "Not synced yet: click Sync";
				else status = user_name() + ": " + std::to_string(m_list.size()) + " collection(s)";
				pfc::setWindowText(GetDlgItem(IDC_MB_PANEL_STATUS), status.c_str());
				GetDlgItem(IDC_MB_PANEL_SYNC).EnableWindow(signed_in() && !is_syncing());
				fill_items();
			}

			void fill_items()
			{
				m_rows.clear();
				m_items.SetRedraw(FALSE);
				m_items.DeleteAllItems();
				const collection* c = selected();
				bool any_local = false;
				if (c)
				{
					const int f = m_filter.GetCurSel();
					for (size_t i = 0; i < c->items.size(); ++i)
					{
						const auto& it = c->items[i];
						const bool local = is_local(c->type, it.mbid);
						any_local |= local;
						if ((f == filter_local && !local) || (f == filter_missing && local)) continue;
						int row = m_items.InsertItem((int)m_rows.size(), os(it.title.empty() ? it.mbid : it.title).c_str());
						m_items.SetItemText(row, 1, os(it.artist).c_str());
						m_items.SetItemText(row, 2, local ? L"Yes" : L"Missing");
						m_rows.push_back({ i, local });
					}
				}
				m_items.SetRedraw(TRUE);
				m_items.Invalidate();
				GetDlgItem(IDC_MB_PANEL_PLAY).EnableWindow(any_local);
			}

			// ---- actions ----

			void OnFilter(UINT, int, CWindow)
			{
				prefs::panel_filter = m_filter.GetCurSel();
				fill_items();
			}

			void play(bool start)
			{
				if (const collection* c = selected()) fill_playlist(*c, start);
			}

			void OnPlay(UINT, int, CWindow) { play(true); }
			void OnSync(UINT, int, CWindow) { sync(true); }
			void OnNew(UINT, int, CWindow) { create_collection(); }

			LRESULT OnCollectionChanged(LPNMHDR hdr)
			{
				auto nm = reinterpret_cast<NMLISTVIEW*>(hdr);
				if (m_filling || !(nm->uChanged & LVIF_STATE) || !(nm->uNewState & LVIS_SELECTED)) return 0;
				if (nm->iItem >= 0 && (size_t)nm->iItem < m_list.size())
				{
					m_selected = m_list[nm->iItem].id;
					fill_items();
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
				enum { cmd_play = 1, cmd_send, cmd_open, cmd_sync, cmd_delete, cmd_item_play, cmd_item_open, cmd_item_remove };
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
					append(MF_STRING, cmd_delete, L"Delete...");
				}
				else
				{
					int row = m_items.GetNextItem(-1, LVNI_SELECTED);
					if (row < 0) { DestroyMenu(hmenu); return; }
					const bool local = (size_t)row < m_rows.size() && m_rows[row].local;
					append(MF_STRING | (local ? 0 : MF_GRAYED), cmd_item_play, L"Play");
					append(MF_STRING, cmd_item_open, L"Open on MusicBrainz");
					append(MF_SEPARATOR, 0, nullptr);
					append(MF_STRING, cmd_item_remove, L"Remove from collection");
				}
				const int cmd = (int)TrackPopupMenu(hmenu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0, m_hWnd, nullptr);
				DestroyMenu(hmenu);
				c = selected();
				if (!c) return;
				const std::string id = c->id, type = c->type;
				switch (cmd)
				{
				case cmd_play: play(true); break;
				case cmd_send: play(false); break;
				case cmd_open: open_entity("collection", id); break;
				case cmd_sync: sync(true); break;
				case cmd_delete: delete_collection(id); break;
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

			CComboBox m_filter;
			CListViewCtrl m_collections, m_items;
			std::vector<collection> m_list;
			std::vector<size_t> m_local;
			std::vector<row_t> m_rows;
			std::string m_selected;
			bool m_filling = false, m_native_items = true;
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

		private:
			ui_element_instance_callback::ptr m_callback;
		};

		static service_factory_single_t<ui_element_impl<dui_panel>> g_dui_panel;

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
}
