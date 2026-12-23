#include "stdafx.h"
#include "foobar2000/helpers/notifyList.h"

namespace lbz
{
	static notifyList3<mainmenu_commands_v3::state_callback> submission_callbacks;

	void notify_submission_changed()
	{
		for (auto* callback : submission_callbacks)
			callback->menu_state_changed(guids::mainmenu_command, pfc::guid_null);
	}

	class lbz_mainmenu_commands : public mainmenu_commands_v3
	{
	public:
		t_uint32 get_command_count() override { return 1; }

		GUID get_command(t_uint32 index) override
		{
			if (index != 0) uBugCheck();
			return guids::mainmenu_command;
		}

		GUID get_parent() override { return guids::mainmenu_group; }
		t_uint32 get_sort_priority() override { return sort_priority_base; }

		void get_name(t_uint32, pfc::string_base& out) override { out = "Enable submission"; }

		bool get_description(t_uint32, pfc::string_base& out) override
		{
			out = "Turn listen submission on or off without affecting love or hate.";
			return true;
		}

		bool get_display(t_uint32 index, pfc::string_base& out, t_uint32& flags) override
		{
			get_name(index, out);
			flags = 0;
			if (!is_valid_token()) flags |= flag_disabled;
			else if (prefs::check_enabled.get_value()) flags |= flag_checked;
			return true;
		}

		void execute(t_uint32, service_ptr_t<service_base>) override
		{
			if (!is_valid_token()) return;
			prefs::check_enabled = !prefs::check_enabled.get_value();
			notify_submission_changed();
		}

		uint32_t allowed_check_flags(uint32_t, const GUID&) override { return flag_checked; }
		void add_state_callback(state_callback* callback) override { submission_callbacks.add(callback); }
		void remove_state_callback(state_callback* callback) override { submission_callbacks.remove(callback); }
	};

	FB2K_SERVICE_FACTORY_PARAMS(mainmenu_group_popup_impl, guids::mainmenu_group, mainmenu_groups::playback, mainmenu_commands::sort_priority_dontcare, "ListenBrainz");
	FB2K_SERVICE_FACTORY(lbz_mainmenu_commands);
}
