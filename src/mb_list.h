#pragma once

namespace lbz::mb
{
	// Replaces a dialog's report list view with the list control foobar2000's dark mode uses (as its hooks
	// would), but one that asks its parent for its colors: WM_MB_LIST_COLOR with the GetSysColor index in
	// wParam and a COLORREF* in lParam, which the parent sets to override the color (Default UI colors).
	HWND replace_list_view(HWND list);
	static constexpr UINT WM_MB_LIST_COLOR = WM_APP + 0x4d45;
}
