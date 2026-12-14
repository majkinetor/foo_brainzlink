#include "stdafx.h"
#include "musicbrainz.h"
#include "foobar2000/SDK/coreDarkMode.h"
#include <deque>
#include <mutex>

// The MusicBrainz log: what sign-in, sync, the web service and the collection commands did, in
// a window of its own (Playback > MusicBrainz > Log) so it needn't be dug out of the console.
namespace lbz::mb
{
	namespace
	{
		constexpr size_t max_lines = 5000;

		std::mutex log_mutex;
		std::deque<std::pair<uint64_t, std::string>> lines; // sequence number, text
		uint64_t next_seq = 1;
		HWND log_window = nullptr; // main thread only

		static constexpr UINT WM_MB_LOG = WM_APP + 0x4d43;

		std::string stamp()
		{
			SYSTEMTIME t;
			GetLocalTime(&t);
			char buf[32];
			sprintf_s(buf, "%02u:%02u:%02u.%03u  ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
			return buf;
		}

		class log_dialog : public CDialogImpl<log_dialog>
		{
		public:
			enum { IDD = IDD_MB_LOG };

			BEGIN_MSG_MAP_EX(log_dialog)
				MSG_WM_INITDIALOG(OnInitDialog)
				MSG_WM_DESTROY(OnDestroy)
				MSG_WM_SIZE(OnSize)
				MSG_WM_GETMINMAXINFO(OnGetMinMaxInfo)
				MSG_WM_TIMER(OnTimer)
				MESSAGE_HANDLER_EX(WM_MB_LOG, OnLog)
				COMMAND_ID_HANDLER_EX(IDC_MB_LOG_COPY, OnCopy)
				COMMAND_ID_HANDLER_EX(IDC_MB_LOG_CLEAR, OnClear)
				COMMAND_ID_HANDLER_EX(IDCANCEL, OnClose)
			END_MSG_MAP()

			void OnFinalMessage(HWND) override { delete this; }

		private:
			BOOL OnInitDialog(CWindow, LPARAM)
			{
				m_text = GetDlgItem(IDC_MB_LOG_TEXT);
				m_text.SetLimitText(0);
				m_font.CreatePointFont(90, L"Consolas");
				m_text.SetFont(m_font);
				CRect client, text, button;
				GetClientRect(&client);
				m_text.GetWindowRect(&text);
				ScreenToClient(&text);
				GetDlgItem(IDCANCEL).GetWindowRect(&button);
				ScreenToClient(&button);
				m_margin = text.left;
				m_button = button.Size();
				m_gap = client.right - button.right;
				CRect window;
				GetWindowRect(&window);
				m_min = CSize(window.Width() / 2, window.Height() / 2);

				m_hooks.AddDialogWithControls(*this);
				modeless_dialog_manager::g_add(m_hWnd);
				log_window = m_hWnd;
				show_all();
				return TRUE;
			}

			void OnDestroy()
			{
				KillTimer(1);
				if (log_window == m_hWnd) log_window = nullptr;
				modeless_dialog_manager::g_remove(m_hWnd);
			}

			void OnSize(UINT, CSize size)
			{
				if (!m_text) return;
				const int w = size.cx, h = size.cy, bw = m_button.cx, bh = m_button.cy;
				const int bottom = h - m_gap - bh;
				m_text.MoveWindow(m_margin, m_margin, (std::max)(0, w - 2 * m_margin), (std::max)(0, bottom - m_gap - m_margin));
				int x = w - m_gap - bw;
				for (int id : { IDCANCEL, IDC_MB_LOG_CLEAR, IDC_MB_LOG_COPY })
				{
					GetDlgItem(id).MoveWindow(x, bottom, bw, bh);
					x -= bw + 4;
				}
				Invalidate();
			}

			void OnGetMinMaxInfo(LPMINMAXINFO mmi)
			{
				mmi->ptMinTrackSize.x = m_min.cx;
				mmi->ptMinTrackSize.y = m_min.cy;
			}

			// New lines arrive from any thread: show them at most four times a second.
			LRESULT OnLog(UINT, WPARAM, LPARAM)
			{
				if (!m_pending)
				{
					m_pending = true;
					SetTimer(1, 250);
				}
				return 0;
			}

			void OnTimer(UINT_PTR id)
			{
				if (id != 1) return;
				KillTimer(1);
				m_pending = false;
				append_new();
			}

			void show_all()
			{
				std::string text;
				{
					std::lock_guard<std::mutex> lock(log_mutex);
					for (const auto& [seq, line] : lines) text += line + "\r\n";
					m_shown = lines.empty() ? next_seq - 1 : lines.back().first;
				}
				pfc::setWindowText(m_text, text.c_str());
				scroll_to_end();
			}

			void append_new()
			{
				std::string text;
				bool rebuild = false;
				{
					std::lock_guard<std::mutex> lock(log_mutex);
					// lines dropped off the front past what is shown, or a clear: show it all again
					if (lines.empty() || lines.front().first > m_shown + 1) rebuild = m_shown + 1 < next_seq;
					if (!rebuild)
					{
						for (const auto& [seq, line] : lines)
							if (seq > m_shown) text += line + "\r\n";
						if (!lines.empty()) m_shown = lines.back().first;
					}
				}
				if (rebuild)
				{
					show_all();
					return;
				}
				if (text.empty()) return;
				const int end = m_text.GetWindowTextLength();
				m_text.SetSel(end, end);
				m_text.ReplaceSel(pfc::stringcvt::string_os_from_utf8(text.c_str()));
				scroll_to_end();
			}

			void scroll_to_end()
			{
				const int end = m_text.GetWindowTextLength();
				m_text.SetSel(end, end);
				m_text.ScrollCaret();
			}

			void OnCopy(UINT, int, CWindow)
			{
				int start = 0, end = 0;
				m_text.GetSel(start, end);
				if (start == end) m_text.SetSel(0, -1);
				m_text.Copy();
				if (start == end) m_text.SetSel(start, end);
			}

			void OnClear(UINT, int, CWindow)
			{
				{
					std::lock_guard<std::mutex> lock(log_mutex);
					lines.clear();
					m_shown = next_seq - 1;
				}
				pfc::setWindowText(m_text, "");
			}

			void OnClose(UINT, int, CWindow)
			{
				DestroyWindow();
			}

			CEdit m_text;
			CFont m_font;
			CSize m_button, m_min;
			int m_margin = 0, m_gap = 0;
			uint64_t m_shown = 0;
			bool m_pending = false;
			fb2k::CCoreDarkModeHooks m_hooks;
		};
	}

	void log_line(const std::string& line, bool console)
	{
		{
			std::lock_guard<std::mutex> lock(log_mutex);
			lines.emplace_back(next_seq++, stamp() + line);
			while (lines.size() > max_lines) lines.pop_front();
		}
		if (console) spam(line.c_str());
		fb2k::inMainThread([]()
			{
				if (log_window) PostMessage(log_window, WM_MB_LOG, 0, 0);
			});
	}

	void show_log()
	{
		if (log_window)
		{
			if (IsIconic(log_window)) ShowWindow(log_window, SW_RESTORE);
			SetForegroundWindow(log_window);
			return;
		}
		auto* dlg = new log_dialog();
		if (!dlg->Create(core_api::get_main_window()))
		{
			delete dlg;
			return;
		}
		dlg->ShowWindow(SW_SHOW);
	}
}
