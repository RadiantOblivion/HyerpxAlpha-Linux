#include "hyperxApp.h"

#include <glib.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wx/filename.h>
#include <wx/stdpaths.h>

#include <cstdlib>

#include "hyperxFrame.h"

// App
hyperxApp::hyperxApp(bool systray, bool debug) : systray(systray), debug(debug) {}
hyperxApp::~hyperxApp() {}

bool hyperxApp::OnInit() {
  // Match hyperx-alpha.desktop so Wayland compositors (e.g. KWin) map the app icon
  SetAppName(_T("hyperx-alpha"));
  SetClassName(_T("hyperx-alpha"));
  g_set_prgname("hyperx-alpha");

  wxImage::AddHandler(new wxPNGHandler);

  // Find asset directory: check next to binary first, then /usr/share/hyperx/
  wxString runDir;
  char* resolved_path = realpath("/proc/self/exe", nullptr);
  if (resolved_path != nullptr) {
    runDir = wxFileName::FileName(wxString::FromUTF8(resolved_path))
                 .GetPathWithSep();
    free(resolved_path);
  } else {
    runDir = wxFileName::FileName(wxStandardPaths::Get().GetExecutablePath())
                 .GetPathWithSep();
  }

  struct stat st;
  wxString shareDir = "/usr/share/hyperx/";
  if ((runDir.IsEmpty() ||
       stat((runDir + "img/hyperx.png").mb_str(), &st) != 0) &&
      stat((shareDir + "img/hyperx.png").mb_str(), &st) == 0) {
    runDir = shareDir;
  }

  try {
    m_frame = new hyperxFrame(_T("HyperX Alpha"), wxDefaultPosition,
                              wxSize(200, 400), runDir, this, systray, debug);
  } catch (std::exception& e) {
    std::cout << e.what() << std::endl;
    return false;
  }
  SetTopWindow(m_frame);
  return true;
}

// start the application from here
// wxIMPLEMENT_APP(hyperxApp);
