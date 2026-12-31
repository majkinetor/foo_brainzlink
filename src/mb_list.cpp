#include "stdafx.h"
#include "mb_list.h"
#include <libPPUI/CListControlComplete.h>
#include <libPPUI/CWindowCreateAndDelete.h>
#include <libPPUI/ImplementOnFinalMessage.h>
#include <libPPUI/CListControl-Cells.h>
#include <libPPUI/windowLifetime.h>
#include <pfc/string-conv-lite.h>

// libPPUI's list view substitute, compiled again on a base that takes its colors from the parent window.
namespace lbz_mb_list
{
	class parent_colors : public CListControlComplete
	{
	public:
		COLORREF GetSysColorHook(int index) const override
		{
			COLORREF c = CLR_INVALID;
			if (m_hWnd) ::SendMessage(GetParent(), lbz::mb::WM_MB_LIST_COLOR, (WPARAM)index, (LPARAM)&c);
			return c != CLR_INVALID ? c : CListControlComplete::GetSysColorHook(index);
		}
	};
}

#define CListControlComplete lbz_mb_list::parent_colors
#define CListControl_ReplaceListView lbz_mb_replace_list_view
#define CListControl_ReplaceListBox lbz_mb_replace_list_box
#include <libPPUI/CListControl-Subst.cpp>
#undef CListControlComplete
#undef CListControl_ReplaceListView
#undef CListControl_ReplaceListBox

namespace lbz::mb
{
	HWND replace_list_view(HWND list) { return lbz_mb_replace_list_view(list); }
}
