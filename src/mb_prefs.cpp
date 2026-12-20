#include "stdafx.h"
#include "musicbrainz.h"
#include "foobar2000/SDK/coreDarkMode.h"
#include <memory>
#include <vector>

// Preferences page Tools > BrainzLink > MusicBrainz: server, OAuth client, sign-in, startup sync.
namespace lbz::mb
{
	class mb_preferences_instance : public CDialogImpl<mb_preferences_instance>, public preferences_page_instance
	{
	public:
		mb_preferences_instance(preferences_page_callback::ptr callback) : m_callback(callback) {}
		~mb_preferences_instance() { *m_alive = false; }

		enum { IDD = IDD_MB_PREFERENCES };

		BEGIN_MSG_MAP_EX(mb_preferences_instance)
			MSG_WM_INITDIALOG(OnInitDialog)
			MSG_WM_DESTROY(OnDestroy)
			MESSAGE_HANDLER_EX(WM_MB_CHANGED, OnMbChanged)
			COMMAND_HANDLER_EX(IDC_MB_SERVER, CBN_SELCHANGE, OnChanged)
			COMMAND_HANDLER_EX(IDC_MB_CUSTOM_URL, EN_CHANGE, OnChanged)
			COMMAND_HANDLER_EX(IDC_MB_CLIENT_ID, EN_CHANGE, OnChanged)
			COMMAND_HANDLER_EX(IDC_MB_FOLLOWED, EN_CHANGE, OnChanged)
			COMMAND_HANDLER_EX(IDC_MB_CLIENT_SECRET, EN_CHANGE, OnChanged)
			COMMAND_HANDLER_EX(IDC_MB_SYNC_STARTUP, BN_CLICKED, OnChanged)
			COMMAND_HANDLER_EX(IDC_MB_CODE, EN_CHANGE, OnCodeChanged)
			COMMAND_HANDLER_EX(IDC_MB_SIGN_IN, BN_CLICKED, OnSignIn)
			COMMAND_HANDLER_EX(IDC_MB_SUBMIT_CODE, BN_CLICKED, OnSubmitCode)
			COMMAND_HANDLER_EX(IDC_MB_SYNC_NOW, BN_CLICKED, OnSyncNow)
		END_MSG_MAP()

		BOOL OnInitDialog(CWindow, LPARAM)
		{
			m_server = GetDlgItem(IDC_MB_SERVER);
			for (const wchar_t* s : { L"musicbrainz.org", L"beta.musicbrainz.org", L"test.musicbrainz.org (sandbox)", L"Custom" }) m_server.AddString(s);
			m_server.SetCurSel((int)prefs::server.get_value());
			m_custom = GetDlgItem(IDC_MB_CUSTOM_URL);
			pfc::setWindowText(m_custom, prefs::custom_url);
			m_custom.SetCueBannerText(L"https://musicbrainz.example.org");
			m_client_id = GetDlgItem(IDC_MB_CLIENT_ID);
			pfc::setWindowText(m_client_id, prefs::client_id);
			m_client_secret = GetDlgItem(IDC_MB_CLIENT_SECRET);
			pfc::setWindowText(m_client_secret, prefs::client_secret);
			m_code = GetDlgItem(IDC_MB_CODE);
			m_code.SetCueBannerText(L"Paste the code from MusicBrainz");
			m_sync_startup = GetDlgItem(IDC_MB_SYNC_STARTUP);
			m_sync_startup.SetCheck(prefs::sync_startup.get_value());
			m_followed = GetDlgItem(IDC_MB_FOLLOWED);
			pfc::setWindowText(m_followed, prefs::followed);

			// Where each control sits with the Custom rows shown; without them, the rest moves up.
			for (CWindow w = GetWindow(GW_CHILD); w; w = w.GetWindow(GW_HWNDNEXT))
			{
				CRect rc;
				w.GetWindowRect(&rc);
				ScreenToClient(&rc);
				m_layout.emplace_back(w, rc);
			}
			CRect custom_rc, group_rc;
			GetDlgItem(IDC_MB_CUSTOM_URL).GetWindowRect(&custom_rc);
			GetDlgItem(IDC_MB_ACCOUNT_GROUP).GetWindowRect(&group_rc);
			m_custom_height = group_rc.top - custom_rc.top;
			ScreenToClient(&group_rc);
			m_below_top = group_rc.top;

			m_hooks.AddDialogWithControls(*this);
			register_view(m_hWnd);
			update();
			return FALSE;
		}

		void OnDestroy()
		{
			unregister_view(m_hWnd);
			*m_alive = false;
		}

		// Sync started or ended, or the account changed: show where it stands.
		LRESULT OnMbChanged(UINT, WPARAM, LPARAM)
		{
			if (m_busy || m_waiting_code) return 0;
			if (is_syncing()) status("Syncing collections...");
			else if (m_sync_shown)
			{
				std::string result = last_sync_result();
				if (!result.empty()) status(result.c_str());
			}
			m_sync_shown = is_syncing() || m_sync_shown;
			update();
			return 0;
		}

		uint32_t get_state() override
		{
			uint32_t state = preferences_state::resettable | preferences_state::dark_mode_supported;
			if (has_changed()) state |= preferences_state::changed;
			return state;
		}

		void apply() override
		{
			prefs::server = selected_server();
			prefs::custom_url = pfc::getWindowText(m_custom);
			prefs::client_id = pfc::getWindowText(m_client_id);
			prefs::client_secret = pfc::getWindowText(m_client_secret);
			prefs::sync_startup = m_sync_startup.IsChecked();
			prefs::followed = pfc::getWindowText(m_followed);
			notify_views();
			update();
		}

		void reset() override
		{
			m_server.SetCurSel(server_production);
			pfc::setWindowText(m_custom, "");
			pfc::setWindowText(m_client_id, "");
			pfc::setWindowText(m_client_secret, "");
			m_sync_startup.SetCheck(false);
			pfc::setWindowText(m_followed, "");
			update();
			m_callback->on_state_changed();
		}

	private:
		int selected_server()
		{
			int s = m_server.GetCurSel();
			return s < 0 ? (int)server_production : s;
		}

		bool has_changed()
		{
			if (selected_server() != (int)prefs::server.get_value()) return true;
			if (!pfc::getWindowText(m_custom).equals(prefs::custom_url)) return true;
			if (!pfc::getWindowText(m_client_id).equals(prefs::client_id)) return true;
			if (!pfc::getWindowText(m_client_secret).equals(prefs::client_secret)) return true;
			if (m_sync_startup.IsChecked() != prefs::sync_startup.get_value()) return true;
			if (!pfc::getWindowText(m_followed).equals(prefs::followed)) return true;
			return false;
		}

		void update()
		{
			const int kind = selected_server();
			// The listed servers use BrainzLink's own application: only Custom shows its URL and client.
			const bool custom = kind == server_custom;
			for (int id : { IDC_MB_CUSTOM_URL_LABEL, IDC_MB_CUSTOM_URL, IDC_MB_CLIENT_ID_LABEL, IDC_MB_CLIENT_ID, IDC_MB_CLIENT_SECRET_LABEL, IDC_MB_CLIENT_SECRET, IDC_MB_CLIENT_NOTE })
				GetDlgItem(id).ShowWindow(custom ? SW_SHOW : SW_HIDE);
			for (const auto& [w, rc] : m_layout)
				if (rc.top >= m_below_top) CWindow(w).SetWindowPos(nullptr, rc.left, rc.top - (custom ? 0 : m_custom_height), 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
			m_client_id.SetCueBannerText(L"Required");
			m_client_secret.SetCueBannerText(L"Required");
			pfc::setWindowText(GetDlgItem(IDC_MB_CLIENT_NOTE), "Register an installed application at <server>/account/applications and enter its client ID and secret.");

			const bool in = signed_in();
			std::string account = in ? "Signed in to " + root() + " as " + user_name() : "Not signed in to " + root();
			pfc::setWindowText(GetDlgItem(IDC_MB_ACCOUNT), account.c_str());
			GetDlgItem(IDC_MB_SYNC_NOW).EnableWindow(in && !is_syncing());
			// One button: Sign in... while signed out, Sign out while signed in.
			CWindow sign = GetDlgItem(IDC_MB_SIGN_IN);
			pfc::setWindowText(sign, in ? "Sign out" : "Sign in...");
			sign.EnableWindow(!m_busy);
			// The code row is for signing in: hidden while signed in.
			const int code_row = in ? SW_HIDE : SW_SHOW;
			for (int id : { IDC_MB_CODE_LABEL, IDC_MB_CODE, IDC_MB_SUBMIT_CODE }) GetDlgItem(id).ShowWindow(code_row);
			m_code.EnableWindow(m_waiting_code && !m_busy);
			GetDlgItem(IDC_MB_SUBMIT_CODE).EnableWindow(m_waiting_code && !m_busy && m_code.GetWindowTextLength() > 0);
		}

		void status(const char* text)
		{
			pfc::setWindowText(GetDlgItem(IDC_MB_SIGN_STATUS), text);
		}

		void OnChanged(UINT, int, CWindow)
		{
			update();
			m_callback->on_state_changed();
		}

		void OnCodeChanged(UINT, int, CWindow)
		{
			update();
		}

		void OnSignIn(UINT, int, CWindow)
		{
			if (signed_in())
			{
				OnSignOut(0, 0, {});
				return;
			}
			// The sign-in goes to the server shown, so keep what is entered.
			if (has_changed())
			{
				apply();
				m_callback->on_state_changed();
			}
			std::string id = prefs::client_id.get_ptr();
			if (id.empty() && !has_builtin_client((int)prefs::server.get_value()))
			{
				status("Enter the client ID and secret of an application registered on this server first.");
				return;
			}
			open_url(authorize_url());
			m_waiting_code = true;
			pfc::setWindowText(m_code, "");
			status("Allow access in the browser, then paste the code MusicBrainz shows here and click Finish sign-in.");
			update();
			m_code.SetFocus();
		}

		void OnSubmitCode(UINT, int, CWindow)
		{
			std::string code = pfc::getWindowText(m_code).get_ptr();
			if (code.empty()) return;
			m_busy = true;
			status("Signing in...");
			update();
			auto alive = m_alive;
			finish_sign_in(code, [this, alive](const std::string& error)
				{
					if (!*alive) return;
					m_busy = false;
					if (error.empty())
					{
						m_waiting_code = false;
						pfc::setWindowText(m_code, "");
						status("Signed in. Syncing collections...");
						m_sync_shown = true;
					}
					else status(("Sign-in failed: " + error).c_str());
					update();
				});
		}

		void OnSignOut(UINT, int, CWindow)
		{
			sign_out();
			status("Signed out. The cached collections were cleared.");
			update();
		}

		void OnSyncNow(UINT, int, CWindow)
		{
			m_sync_shown = true;
			sync(false);
		}

		CComboBox m_server;
		CEdit m_custom, m_client_id, m_client_secret, m_code;
		CCheckBox m_sync_startup;
		CEdit m_followed;
		bool m_waiting_code = false, m_busy = false, m_sync_shown = false;
		std::vector<std::pair<CWindow, CRect>> m_layout;
		int m_custom_height = 0, m_below_top = 0;
		std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
		fb2k::CCoreDarkModeHooks m_hooks;
		preferences_page_callback::ptr m_callback;
	};

	class mb_preferences_page : public preferences_page_impl<mb_preferences_instance>
	{
	public:
		GUID get_guid() override { return guids::prefs_page; }
		GUID get_parent_guid() override { return lbz::guids::preferences_branch; }
		const char* get_name() override { return "MusicBrainz"; }
		bool get_help_url(pfc::string_base& out) override
		{
			out = PFC_string_formatter() << help_url << "#musicbrainz";
			return true;
		}
	};

	FB2K_SERVICE_FACTORY(mb_preferences_page);
}
