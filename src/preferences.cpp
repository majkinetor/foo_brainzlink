#include "stdafx.h"
#include "foobar2000/SDK/coreDarkMode.h"

namespace lbz
{
	namespace prefs
	{
		cfg_bool check_enabled(guids::check_enabled, defaults::check_enabled);
		cfg_bool check_artist_first(guids::check_artist_first, defaults::check_artist_first);
		cfg_bool check_library(guids::check_library, defaults::check_library);
		cfg_bool check_skip(guids::check_skip, defaults::check_skip);
		cfg_bool check_client_details(guids::check_client_details, defaults::check_client_details);
		cfg_bool check_feedback_selection(guids::check_feedback_selection, defaults::check_feedback_selection);
		cfg_bool check_feedback_sync(guids::check_feedback_sync, defaults::check_feedback_sync);
		cfg_bool check_feedback_tag(guids::check_feedback_tag, defaults::check_feedback_tag);
		cfg_string str_feedback_tag(guids::str_feedback_tag, defaults::str_feedback_tag);
		cfg_bool check_skip_hated(guids::check_skip_hated, defaults::check_skip_hated);
		cfg_bool check_radio(guids::check_radio, defaults::check_radio);
		cfg_bool check_radio_split(guids::check_radio_split, defaults::check_radio_split);
		cfg_int int_radio_seconds(guids::int_radio_seconds, defaults::int_radio_seconds);
		cfg_string str_radio_tags(guids::str_radio_tags, defaults::str_radio_tags);
		cfg_bool check_file_tags(guids::check_file_tags, defaults::check_file_tags);
		cfg_string str_file_tags(guids::str_file_tags, defaults::str_file_tags);
		cfg_string str_tag_separators(guids::str_tag_separators, defaults::str_tag_separators);

		cfg_string str_user_token(guids::str_user_token, defaults::str_user_token);
		cfg_string str_api_url(guids::str_api_url, defaults::str_api_url);
		cfg_string str_query(guids::str_query, defaults::str_query);

		listen_cache cache(guids::cache);

		cfg_string str_cache(guids::str_cache, defaults::str_cache);
	}

	class lbz_preferences_page_instance : public CDialogImpl<lbz_preferences_page_instance>, public preferences_page_instance
	{
	public:
		lbz_preferences_page_instance(preferences_page_callback::ptr callback) : m_callback(callback) {}

		BEGIN_MSG_MAP_EX(lbz_preferences_page_instance)
			MSG_WM_INITDIALOG(OnInitDialog)
			COMMAND_RANGE_HANDLER_EX(IDC_CHECK_ENABLED, IDC_EDIT_FEEDBACK_TAG, OnChanged)
			COMMAND_RANGE_HANDLER_EX(IDC_CHECK_RADIO, IDC_EDIT_TAG_SEPARATORS, OnChanged)
			COMMAND_HANDLER_EX(IDC_CHECK_RADIO_SPLIT, BN_CLICKED, OnChanged)
			NOTIFY_HANDLER_EX(IDC_LINK_TOKEN, NM_CLICK, OnLinkClick)
			NOTIFY_HANDLER_EX(IDC_LINK_TOKEN, NM_RETURN, OnLinkClick)
		END_MSG_MAP()

		LRESULT OnLinkClick(LPNMHDR hdr)
		{
			auto link = reinterpret_cast<PNMLINK>(hdr);
			ShellExecuteW(nullptr, L"open", link->item.szUrl, nullptr, nullptr, SW_SHOWNORMAL);
			return 0;
		}

		enum { IDD = IDD_PREFERENCES };

		BOOL OnInitDialog(CWindow, LPARAM)
		{
			const bool enabled = prefs::check_enabled.get_value();

			m_check_enabled = GetDlgItem(IDC_CHECK_ENABLED);
			m_check_enabled.SetCheck(enabled);

			m_check_artist_first = GetDlgItem(IDC_CHECK_ARTIST_FIRST);
			m_check_artist_first.SetCheck(prefs::check_artist_first.get_value());
			m_check_artist_first.EnableWindow(enabled);

			m_check_library = GetDlgItem(IDC_CHECK_LIBRARY);
			m_check_library.SetCheck(prefs::check_library.get_value());
			m_check_library.EnableWindow(enabled);

			m_check_client_details = GetDlgItem(IDC_CHECK_CLIENT_DETAILS);
			m_check_client_details.SetCheck(prefs::check_client_details.get_value());
			m_check_client_details.EnableWindow(enabled);

			m_check_skip = GetDlgItem(IDC_CHECK_SKIP);
			m_check_skip.SetCheck(prefs::check_skip.get_value());
			m_check_skip.EnableWindow(enabled);

			m_check_radio = GetDlgItem(IDC_CHECK_RADIO);
			m_check_radio.SetCheck(prefs::check_radio.get_value());
			m_check_radio.EnableWindow(enabled);
			m_edit_radio_seconds = GetDlgItem(IDC_EDIT_RADIO_SECONDS);
			SetDlgItemInt(IDC_EDIT_RADIO_SECONDS, static_cast<UINT>(prefs::int_radio_seconds.get_value()), FALSE);
			m_edit_radio_seconds.EnableWindow(enabled && prefs::check_radio.get_value());
			m_edit_radio_tags = GetDlgItem(IDC_EDIT_RADIO_TAGS);
			pfc::setWindowText(m_edit_radio_tags, prefs::str_radio_tags);
			m_edit_radio_tags.EnableWindow(enabled && prefs::check_radio.get_value());
			m_check_radio_split = GetDlgItem(IDC_CHECK_RADIO_SPLIT);
			m_check_radio_split.SetCheck(prefs::check_radio_split.get_value());
			m_check_radio_split.EnableWindow(enabled && prefs::check_radio.get_value());
			m_check_file_tags = GetDlgItem(IDC_CHECK_FILE_TAGS);
			m_check_file_tags.SetCheck(prefs::check_file_tags.get_value());
			m_check_file_tags.EnableWindow(enabled);
			m_edit_file_tags = GetDlgItem(IDC_EDIT_FILE_TAGS);
			pfc::setWindowText(m_edit_file_tags, prefs::str_file_tags);
			m_edit_file_tags.SetCueBannerText(pfc::stringcvt::string_os_from_utf8(prefs::defaults::str_file_tags));
			m_edit_file_tags.EnableWindow(enabled && prefs::check_file_tags.get_value());
			m_edit_tag_separators = GetDlgItem(IDC_EDIT_TAG_SEPARATORS);
			pfc::setWindowText(m_edit_tag_separators, prefs::str_tag_separators);
			m_edit_tag_separators.EnableWindow(enabled && prefs::check_file_tags.get_value());

			m_check_feedback_selection = GetDlgItem(IDC_CHECK_FEEDBACK_SELECTION);
			m_check_feedback_selection.SetCheck(prefs::check_feedback_selection.get_value());
			m_check_feedback_sync = GetDlgItem(IDC_CHECK_FEEDBACK_SYNC);
			m_check_feedback_sync.SetCheck(prefs::check_feedback_sync.get_value());
			m_check_feedback_tag = GetDlgItem(IDC_CHECK_FEEDBACK_TAG);
			m_check_feedback_tag.SetCheck(prefs::check_feedback_tag.get_value());
			m_edit_feedback_tag = GetDlgItem(IDC_EDIT_FEEDBACK_TAG);
			pfc::setWindowText(m_edit_feedback_tag, prefs::str_feedback_tag);
			m_edit_feedback_tag.SetCueBannerText(pfc::stringcvt::string_os_from_utf8(prefs::defaults::str_feedback_tag));
			m_edit_feedback_tag.EnableWindow(prefs::check_feedback_tag.get_value());

			m_edit_user_token = GetDlgItem(IDC_EDIT_USER_TOKEN);
			pfc::setWindowText(m_edit_user_token, prefs::str_user_token);
			m_edit_user_token.EnableWindow(enabled);

			m_edit_api_url = GetDlgItem(IDC_EDIT_API_URL);
			pfc::setWindowText(m_edit_api_url, prefs::str_api_url);
			m_edit_api_url.SetCueBannerText(pfc::stringcvt::string_os_from_utf8(prefs::defaults::str_api_url));
			m_edit_api_url.EnableWindow(enabled);

			m_edit_query = GetDlgItem(IDC_EDIT_QUERY);
			pfc::setWindowText(m_edit_query, prefs::str_query);
			m_edit_query.EnableWindow(enabled && prefs::check_skip.get_value());

			m_hooks.AddDialogWithControls(*this);
			return FALSE;
		}

		uint32_t get_state() override
		{
			auto has_changed = [&]()
			{
				if (m_check_enabled.IsChecked() != prefs::check_enabled.get_value()) return true;
				if (m_check_artist_first.IsChecked() != prefs::check_artist_first.get_value()) return true;
				if (m_check_library.IsChecked() != prefs::check_library.get_value()) return true;
				if (m_check_client_details.IsChecked() != prefs::check_client_details.get_value()) return true;
				if (m_check_skip.IsChecked() != prefs::check_skip.get_value()) return true;
				if (m_check_radio.IsChecked() != prefs::check_radio.get_value()) return true;
				if (m_check_radio_split.IsChecked() != prefs::check_radio_split.get_value()) return true;
				if (static_cast<t_int64>(GetDlgItemInt(IDC_EDIT_RADIO_SECONDS, nullptr, FALSE)) != prefs::int_radio_seconds.get_value()) return true;
				if (!pfc::getWindowText(m_edit_radio_tags).equals(prefs::str_radio_tags)) return true;
				if (m_check_file_tags.IsChecked() != prefs::check_file_tags.get_value()) return true;
				if (!pfc::getWindowText(m_edit_file_tags).equals(prefs::str_file_tags)) return true;
				if (!pfc::getWindowText(m_edit_tag_separators).equals(prefs::str_tag_separators)) return true;
				if (m_check_feedback_selection.IsChecked() != prefs::check_feedback_selection.get_value()) return true;
				if (m_check_feedback_sync.IsChecked() != prefs::check_feedback_sync.get_value()) return true;
				if (m_check_feedback_tag.IsChecked() != prefs::check_feedback_tag.get_value()) return true;
				if (!pfc::getWindowText(m_edit_feedback_tag).equals(prefs::str_feedback_tag)) return true;
				if (!pfc::getWindowText(m_edit_user_token).equals(prefs::str_user_token)) return true;
				if (!pfc::getWindowText(m_edit_api_url).equals(prefs::str_api_url)) return true;
				if (!pfc::getWindowText(m_edit_query).equals(prefs::str_query)) return true;
				return false;
			}();

			uint32_t state = preferences_state::resettable | preferences_state::dark_mode_supported;
			if (has_changed) state |= preferences_state::changed;
			return state;
		}

		void apply() override
		{
			prefs::check_enabled = m_check_enabled.IsChecked();
			prefs::check_artist_first = m_check_artist_first.IsChecked();
			prefs::check_library = m_check_library.IsChecked();
			prefs::check_client_details = m_check_client_details.IsChecked();
			prefs::check_skip = m_check_skip.IsChecked();
			prefs::check_radio = m_check_radio.IsChecked();
			prefs::check_radio_split = m_check_radio_split.IsChecked();
			prefs::int_radio_seconds = GetDlgItemInt(IDC_EDIT_RADIO_SECONDS, nullptr, FALSE);
			prefs::str_radio_tags = pfc::getWindowText(m_edit_radio_tags);
			prefs::check_file_tags = m_check_file_tags.IsChecked();
			prefs::str_file_tags = pfc::getWindowText(m_edit_file_tags);
			prefs::str_tag_separators = pfc::getWindowText(m_edit_tag_separators);
			prefs::check_feedback_selection = m_check_feedback_selection.IsChecked();
			prefs::check_feedback_sync = m_check_feedback_sync.IsChecked();
			prefs::check_feedback_tag = m_check_feedback_tag.IsChecked();
			prefs::str_feedback_tag = pfc::getWindowText(m_edit_feedback_tag);
			prefs::str_user_token = pfc::getWindowText(m_edit_user_token);
			prefs::str_api_url = pfc::getWindowText(m_edit_api_url);
			prefs::str_query = pfc::getWindowText(m_edit_query);
		}

		void on_change()
		{
			const bool enabled = m_check_enabled.IsChecked();
			m_check_artist_first.EnableWindow(enabled);
			m_check_library.EnableWindow(enabled);
			m_check_client_details.EnableWindow(enabled);
			m_check_skip.EnableWindow(enabled);
			m_edit_user_token.EnableWindow(enabled);
			m_edit_api_url.EnableWindow(enabled);
			m_edit_query.EnableWindow(enabled && m_check_skip.IsChecked());
			m_check_radio.EnableWindow(enabled);
			m_edit_radio_seconds.EnableWindow(enabled && m_check_radio.IsChecked());
			m_edit_radio_tags.EnableWindow(enabled && m_check_radio.IsChecked());
			m_check_radio_split.EnableWindow(enabled && m_check_radio.IsChecked());
			m_check_file_tags.EnableWindow(enabled);
			m_edit_file_tags.EnableWindow(enabled && m_check_file_tags.IsChecked());
			m_edit_tag_separators.EnableWindow(enabled && m_check_file_tags.IsChecked());
			m_edit_feedback_tag.EnableWindow(m_check_feedback_tag.IsChecked());

			m_callback->on_state_changed();
		}

		void reset() override
		{
			m_check_enabled.SetCheck(prefs::defaults::check_enabled);
			m_check_artist_first.SetCheck(prefs::defaults::check_artist_first);
			m_check_library.SetCheck(prefs::defaults::check_library);
			m_check_client_details.SetCheck(prefs::defaults::check_client_details);
			m_check_skip.SetCheck(prefs::defaults::check_skip);
			m_check_radio.SetCheck(prefs::defaults::check_radio);
			m_check_radio_split.SetCheck(prefs::defaults::check_radio_split);
			SetDlgItemInt(IDC_EDIT_RADIO_SECONDS, prefs::defaults::int_radio_seconds, FALSE);
			pfc::setWindowText(m_edit_radio_tags, prefs::defaults::str_radio_tags);
			m_check_file_tags.SetCheck(prefs::defaults::check_file_tags);
			pfc::setWindowText(m_edit_file_tags, prefs::defaults::str_file_tags);
			pfc::setWindowText(m_edit_tag_separators, prefs::defaults::str_tag_separators);
			m_check_feedback_selection.SetCheck(prefs::defaults::check_feedback_selection);
			m_check_feedback_sync.SetCheck(prefs::defaults::check_feedback_sync);
			m_check_feedback_tag.SetCheck(prefs::defaults::check_feedback_tag);
			pfc::setWindowText(m_edit_feedback_tag, prefs::defaults::str_feedback_tag);
			pfc::setWindowText(m_edit_user_token, prefs::defaults::str_user_token);
			pfc::setWindowText(m_edit_api_url, prefs::defaults::str_api_url);
			pfc::setWindowText(m_edit_query, prefs::defaults::str_query);

			on_change();
		}

		void OnChanged(UINT, int, CWindow)
		{
			on_change();
		}

	private:
		CCheckBox m_check_feedback_selection, m_check_feedback_sync, m_check_feedback_tag, m_check_enabled, m_check_library, m_check_client_details, m_check_skip, m_check_artist_first, m_check_radio, m_check_radio_split, m_check_file_tags;
		CEdit m_edit_radio_seconds, m_edit_radio_tags, m_edit_file_tags, m_edit_tag_separators, m_edit_user_token, m_edit_api_url, m_edit_query, m_edit_feedback_tag;
		fb2k::CCoreDarkModeHooks m_hooks;
		preferences_page_callback::ptr m_callback;
	};

	class lbz_preferences_page_impl : public preferences_page_impl<lbz_preferences_page_instance>
	{
	public:
		GUID get_guid() override
		{
			return guids::preferences_page;
		}

		GUID get_parent_guid() override
		{
			return guids::preferences_branch;
		}

		bool get_help_url(pfc::string_base& out) override
		{
			out.set_string(help_url);
			return true;
		}

		const char* get_name() override
		{
			return "ListenBrainz";
		}
	};

	FB2K_SERVICE_FACTORY(lbz_preferences_page_impl);
	static preferences_branch_factory g_preferences_branch(guids::preferences_branch, preferences_page::guid_tools, component_name);
}
