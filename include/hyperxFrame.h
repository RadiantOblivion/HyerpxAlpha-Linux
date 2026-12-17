#ifndef __HYPERXFRAME_H
#define __HYPERXFRAME_H

#include <wx/wx.h>

#include <atomic>
#include <fstream>
#include <memory>
#include <thread>

#include "SwitchCtrl.h"
#include "TrayIcon.h"
#include "alpha_w.h"

// main window
class hyperxFrame : public wxFrame {
 public:
  hyperxFrame(const wxChar* title, const wxPoint& pos, const wxSize& size,
              const wxChar* runDir, wxApp* app, bool useTray = false,
              bool debug = false);

 private:
  wxApp* app;
  bool useTray = false;
  bool debug = false;
  // Main layout
  std::unique_ptr<TrayIcon> trayIcon;
  bool taskAvailable = false;
  wxButton* quitButton;
  wxButton* hideButton;
  wxString m_runDir;
  wxStaticText* connectedLabel;

  // features box
  wxStaticText* sleepTimerLabel;
  wxChoice* sleepTimer;
  wxStaticText* voicePromptLabel;
  wxSwitchCtrl* voicePrompt;
  wxStaticText* micMonitorLabel;
  wxSwitchCtrl* micMonitor;
  wxStaticText* micMuteLabel;

  // headset data
  std::unique_ptr<headset> m_headset;
  sleep_time sleep = sleep_time::S10;
  connection_status status = connection_status::DISCONNECTED;
  unsigned int battery = 0;
  bool micMuted = false;
  bool charging = false;
  bool voice = false;
  bool mic_monitor = false;
  unsigned long identifier = 0;
  const wxArrayString choices = {_T("10 Minutes"), _T("20 Minutes"),
                                 _T("30 Minutes")};

  // callback functions for controls
  void createFrame();
  void setTaskIcon();
  void toggleWindow();
  void showWindowFromTray();
  void hideWindowToTray();
  void onConnect();
  void onDisconnect();
  void sleepChoice(wxCommandEvent&);
  void voiceSwitch(wxCommandEvent&);
  void micSwitch(wxCommandEvent&);
  void quit(wxCommandEvent&);

  // timer Event
  std::unique_ptr<wxTimer> timer;
  std::unique_ptr<wxTimer> settingsTimer;
  void on_timer(wxTimerEvent&);

  // read loop for headset
  std::atomic<bool> running;
  std::thread t;
  void read_loop();

  // settings persistence
  wxString m_configPath;
  void saveSettings();
  void loadAndApplySettings();
};
#endif
