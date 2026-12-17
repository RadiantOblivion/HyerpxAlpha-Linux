#ifndef TRAYICON_H
#define TRAYICON_H

#include <gio/gio.h>
#include <wx/taskbar.h>
#include <wx/wx.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

/**
 * Cross-backend system tray icon supporting D-Bus StatusNotifierItem (Wayland /
 * KDE Plasma / GNOME AppIndicator) with fallback to wxTaskBarIcon on legacy X11.
 */
class TrayIcon {
 public:
  using ActivateCallback = std::function<void()>;
  using QuitCallback = std::function<void()>;
  using IsShownCallback = std::function<bool()>;

  TrayIcon(ActivateCallback onActivate, QuitCallback onQuit,
           IsShownCallback isWindowShown);
  ~TrayIcon();

  TrayIcon(const TrayIcon&) = delete;
  TrayIcon& operator=(const TrayIcon&) = delete;

  bool init();
  void setIcon(const wxString& iconPath, const wxString& tooltip);
  void updateMenuState();
  void removeIcon();
  bool isAvailable() const { return m_mode != Mode::None; }
  wxString takeActivationToken();

 private:
  enum class Mode { None, StatusNotifierItem, WxTaskBar };

  bool initSni();
  bool initWxTaskBar();
  void registerWithWatcher();
  bool loadIconPng(const wxString& iconPath);

  // D-Bus handlers for org.kde.StatusNotifierItem
  static void onSniMethodCall(GDBusConnection* connection, const gchar* sender,
                              const gchar* objectPath,
                              const gchar* interfaceName,
                              const gchar* methodName, GVariant* parameters,
                              GDBusMethodInvocation* invocation,
                              gpointer userData);
  static GVariant* onSniGetProperty(GDBusConnection* connection,
                                    const gchar* sender,
                                    const gchar* objectPath,
                                    const gchar* interfaceName,
                                    const gchar* propertyName, GError** error,
                                    gpointer userData);

  // D-Bus handlers for com.canonical.dbusmenu
  static void onMenuMethodCall(GDBusConnection* connection, const gchar* sender,
                               const gchar* objectPath,
                               const gchar* interfaceName,
                               const gchar* methodName, GVariant* parameters,
                               GDBusMethodInvocation* invocation,
                               gpointer userData);
  static GVariant* onMenuGetProperty(GDBusConnection* connection,
                                     const gchar* sender,
                                     const gchar* objectPath,
                                     const gchar* interfaceName,
                                     const gchar* propertyName, GError** error,
                                     gpointer userData);

  static void onBusNameAcquired(GDBusConnection* connection, const gchar* name,
                                gpointer userData);
  static void onWatcherAppeared(GDBusConnection* connection, const gchar* name,
                                const gchar* nameOwner, gpointer userData);
  static void onWatcherVanished(GDBusConnection* connection, const gchar* name,
                                gpointer userData);

  GVariant* buildIconPixmapVariant() const;
  GVariant* buildEmptyPixmapArray() const;
  GVariant* buildMenuProperties(gint32 id, GVariant* filterProps) const;
  GVariant* buildMenuLayout(gint32 parentId, gint32 recursionDepth,
                            GVariant* filterProps) const;
  void dispatchMenuClick(gint32 id);
  void emitSniSignal(const char* signalName);

  Mode m_mode = Mode::None;
  ActivateCallback m_onActivate;
  QuitCallback m_onQuit;
  IsShownCallback m_isWindowShown;

  // SNI D-Bus state
  GDBusConnection* m_bus = nullptr;
  GDBusNodeInfo* m_sniIntrospection = nullptr;
  GDBusNodeInfo* m_menuIntrospection = nullptr;
  guint m_sniRegId = 0;
  guint m_menuRegId = 0;
  guint m_ownNameId = 0;
  guint m_watchId = 0;
  bool m_nameAcquired = false;
  bool m_watcherPresent = false;
  std::string m_serviceName;
  std::string m_tooltip = "Power Off";
  std::string m_activationToken;

  // Cached ARGB32 icon pixels (network byte order as required by SNI IconPixmap)
  gint32 m_iconWidth = 0;
  gint32 m_iconHeight = 0;
  std::vector<uint8_t> m_iconArgb;

  // Menu state
  guint32 m_menuRevision = 1;
  bool m_lastWindowShown = false;

  // Legacy X11 fallback
  std::unique_ptr<wxTaskBarIcon> m_wxTray;
  wxIcon m_wxIcon;
};

#endif
