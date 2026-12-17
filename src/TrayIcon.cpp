#include "TrayIcon.h"

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>

namespace {

constexpr const char* kSniObjectPath = "/StatusNotifierItem";
constexpr const char* kMenuObjectPath = "/StatusNotifierItem/Menu";
constexpr const char* kWatcherBusName = "org.kde.StatusNotifierWatcher";
constexpr const char* kWatcherObjectPath = "/StatusNotifierWatcher";
constexpr const char* kWatcherInterface = "org.kde.StatusNotifierWatcher";
constexpr const char* kSniInterface = "org.kde.StatusNotifierItem";
constexpr const char* kMenuInterface = "com.canonical.dbusmenu";

constexpr gint32 kMenuIdRoot = 0;
constexpr gint32 kMenuIdToggle = 1;
constexpr gint32 kMenuIdSeparator = 2;
constexpr gint32 kMenuIdQuit = 3;

const char* kSniIntrospectionXml = R"xml(
<node>
  <interface name="org.kde.StatusNotifierItem">
    <property name="Category" type="s" access="read"/>
    <property name="Id" type="s" access="read"/>
    <property name="Title" type="s" access="read"/>
    <property name="Status" type="s" access="read"/>
    <property name="WindowId" type="i" access="read"/>
    <property name="IconThemePath" type="s" access="read"/>
    <property name="Menu" type="o" access="read"/>
    <property name="ItemIsMenu" type="b" access="read"/>
    <property name="IconName" type="s" access="read"/>
    <property name="IconPixmap" type="a(iiay)" access="read"/>
    <property name="OverlayIconName" type="s" access="read"/>
    <property name="OverlayIconPixmap" type="a(iiay)" access="read"/>
    <property name="AttentionIconName" type="s" access="read"/>
    <property name="AttentionIconPixmap" type="a(iiay)" access="read"/>
    <property name="AttentionMovieName" type="s" access="read"/>
    <property name="ToolTip" type="(sa(iiay)ss)" access="read"/>
    <method name="ProvideXdgActivationToken">
      <arg name="token" type="s" direction="in"/>
    </method>
    <method name="ContextMenu">
      <arg name="x" type="i" direction="in"/>
      <arg name="y" type="i" direction="in"/>
    </method>
    <method name="Activate">
      <arg name="x" type="i" direction="in"/>
      <arg name="y" type="i" direction="in"/>
    </method>
    <method name="SecondaryActivate">
      <arg name="x" type="i" direction="in"/>
      <arg name="y" type="i" direction="in"/>
    </method>
    <method name="Scroll">
      <arg name="delta" type="i" direction="in"/>
      <arg name="orientation" type="s" direction="in"/>
    </method>
    <signal name="NewTitle"/>
    <signal name="NewIcon"/>
    <signal name="NewAttentionIcon"/>
    <signal name="NewOverlayIcon"/>
    <signal name="NewMenu"/>
    <signal name="NewToolTip"/>
    <signal name="NewStatus">
      <arg name="status" type="s"/>
    </signal>
  </interface>
</node>
)xml";

const char* kMenuIntrospectionXml = R"xml(
<node>
  <interface name="com.canonical.dbusmenu">
    <property name="Version" type="u" access="read"/>
    <property name="TextDirection" type="s" access="read"/>
    <property name="Status" type="s" access="read"/>
    <property name="IconThemePath" type="as" access="read"/>
    <method name="GetLayout">
      <arg name="parentId" type="i" direction="in"/>
      <arg name="recursionDepth" type="i" direction="in"/>
      <arg name="propertyNames" type="as" direction="in"/>
      <arg name="revision" type="u" direction="out"/>
      <arg name="layout" type="(ia{sv}av)" direction="out"/>
    </method>
    <method name="GetGroupProperties">
      <arg name="ids" type="ai" direction="in"/>
      <arg name="propertyNames" type="as" direction="in"/>
      <arg name="properties" type="a(ia{sv})" direction="out"/>
    </method>
    <method name="GetProperty">
      <arg name="id" type="i" direction="in"/>
      <arg name="name" type="s" direction="in"/>
      <arg name="value" type="v" direction="out"/>
    </method>
    <method name="Event">
      <arg name="id" type="i" direction="in"/>
      <arg name="eventId" type="s" direction="in"/>
      <arg name="data" type="v" direction="in"/>
      <arg name="timestamp" type="u" direction="in"/>
    </method>
    <method name="EventGroup">
      <arg name="events" type="a(isvu)" direction="in"/>
      <arg name="idErrors" type="ai" direction="out"/>
    </method>
    <method name="AboutToShow">
      <arg name="id" type="i" direction="in"/>
      <arg name="needUpdate" type="b" direction="out"/>
    </method>
    <method name="AboutToShowGroup">
      <arg name="ids" type="ai" direction="in"/>
      <arg name="updatesNeeded" type="ai" direction="out"/>
      <arg name="idErrors" type="ai" direction="out"/>
    </method>
    <signal name="ItemsPropertiesUpdated">
      <arg name="updatedProps" type="a(ia{sv})"/>
      <arg name="removedProps" type="a(ias)"/>
    </signal>
    <signal name="LayoutUpdated">
      <arg name="revision" type="u"/>
      <arg name="parent" type="i"/>
    </signal>
    <signal name="ItemActivationRequested">
      <arg name="id" type="i"/>
      <arg name="timestamp" type="u"/>
    </signal>
  </interface>
</node>
)xml";

bool wantsProperty(GVariant* filterProps, const char* propName) {
  if (!filterProps || g_variant_n_children(filterProps) == 0) {
    return true;
  }
  GVariantIter iter;
  const gchar* item = nullptr;
  g_variant_iter_init(&iter, filterProps);
  while (g_variant_iter_next(&iter, "&s", &item)) {
    if (std::strcmp(item, propName) == 0) {
      return true;
    }
  }
  return false;
}

bool isKdeSession() {
  const char* desktop = std::getenv("XDG_CURRENT_DESKTOP");
  if (desktop) {
    std::string upper(desktop);
    std::transform(upper.begin(), upper.end(), upper.begin(),
                   [](unsigned char c) { return std::toupper(c); });
    if (upper.find("KDE") != std::string::npos) {
      return true;
    }
  }
  return false;
}

}  // namespace

TrayIcon::TrayIcon(ActivateCallback onActivate, QuitCallback onQuit,
                   IsShownCallback isWindowShown)
    : m_onActivate(std::move(onActivate)),
      m_onQuit(std::move(onQuit)),
      m_isWindowShown(std::move(isWindowShown)) {
  m_lastWindowShown = m_isWindowShown ? m_isWindowShown() : false;
}

TrayIcon::~TrayIcon() { removeIcon(); }

bool TrayIcon::init() {
  GError* err = nullptr;
  GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &err);
  if (err) {
    g_error_free(err);
    err = nullptr;
  }

  if (bus) {
    bool watcherActive = false;
    GVariant* reply = g_dbus_connection_call_sync(
        bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
        "org.freedesktop.DBus", "NameHasOwner",
        g_variant_new("(s)", kWatcherBusName), G_VARIANT_TYPE("(b)"),
        G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, &err);
    if (err) {
      g_error_free(err);
      err = nullptr;
    }
    if (reply) {
      gboolean hasOwner = FALSE;
      g_variant_get(reply, "(b)", &hasOwner);
      watcherActive = (hasOwner != FALSE);
      g_variant_unref(reply);
    }

    if (watcherActive || isKdeSession()) {
      m_bus = bus;
      if (initSni()) {
        m_mode = Mode::StatusNotifierItem;
        return true;
      }
      m_bus = nullptr;
    }
    g_object_unref(bus);
  }

  if (wxTaskBarIcon::IsAvailable() && initWxTaskBar()) {
    m_mode = Mode::WxTaskBar;
    return true;
  }

  return false;
}

bool TrayIcon::initSni() {
  GError* err = nullptr;
  m_sniIntrospection =
      g_dbus_node_info_new_for_xml(kSniIntrospectionXml, &err);
  if (err || !m_sniIntrospection) {
    if (err) g_error_free(err);
    return false;
  }

  m_menuIntrospection =
      g_dbus_node_info_new_for_xml(kMenuIntrospectionXml, &err);
  if (err || !m_menuIntrospection) {
    if (err) g_error_free(err);
    return false;
  }

  static const GDBusInterfaceVTable sniVTable = {
      &TrayIcon::onSniMethodCall,
      &TrayIcon::onSniGetProperty,
      nullptr,
      {nullptr},
  };
  static const GDBusInterfaceVTable menuVTable = {
      &TrayIcon::onMenuMethodCall,
      &TrayIcon::onMenuGetProperty,
      nullptr,
      {nullptr},
  };

  m_sniRegId = g_dbus_connection_register_object(
      m_bus, kSniObjectPath, m_sniIntrospection->interfaces[0], &sniVTable,
      this, nullptr, &err);
  if (err || m_sniRegId == 0) {
    if (err) g_error_free(err);
    return false;
  }

  m_menuRegId = g_dbus_connection_register_object(
      m_bus, kMenuObjectPath, m_menuIntrospection->interfaces[0], &menuVTable,
      this, nullptr, &err);
  if (err || m_menuRegId == 0) {
    if (err) g_error_free(err);
    return false;
  }

  m_serviceName =
      "org.kde.StatusNotifierItem-" + std::to_string(getpid()) + "-1";

  m_ownNameId = g_bus_own_name_on_connection(
      m_bus, m_serviceName.c_str(), G_BUS_NAME_OWNER_FLAGS_NONE,
      &TrayIcon::onBusNameAcquired, nullptr, this, nullptr);

  m_watchId = g_bus_watch_name_on_connection(
      m_bus, kWatcherBusName, G_BUS_NAME_WATCHER_FLAGS_NONE,
      &TrayIcon::onWatcherAppeared, &TrayIcon::onWatcherVanished, this,
      nullptr);

  return true;
}

bool TrayIcon::initWxTaskBar() {
  m_wxTray = std::make_unique<wxTaskBarIcon>();
  m_wxTray->Bind(wxEVT_TASKBAR_LEFT_DOWN,
                 [this](wxTaskBarIconEvent&) {
                   if (m_onActivate) m_onActivate();
                 });
  m_wxTray->Bind(wxEVT_TASKBAR_RIGHT_DOWN, [this](wxTaskBarIconEvent&) {
    enum { hOPEN = 2525, hQUIT };
    wxMenu* menu = new wxMenu();
    bool shown = m_isWindowShown ? m_isWindowShown() : false;
    menu->Append(hOPEN, shown ? _T("Hide") : _T("Show"), _T(""), wxITEM_NORMAL);
    menu->AppendSeparator();
    menu->Append(hQUIT, _T("Quit"), _T(""), wxITEM_NORMAL);
    menu->Bind(wxEVT_COMMAND_MENU_SELECTED, [this](wxCommandEvent& event) {
      if (event.GetId() == hQUIT && m_onQuit) {
        m_onQuit();
      } else if (event.GetId() == hOPEN && m_onActivate) {
        m_onActivate();
      }
    });
    m_wxTray->PopupMenu(menu);
  });
  return true;
}

void TrayIcon::registerWithWatcher() {
  if (!m_bus || !m_watcherPresent) {
    return;
  }
  const char* targetName = m_nameAcquired
                               ? m_serviceName.c_str()
                               : g_dbus_connection_get_unique_name(m_bus);
  if (!targetName) {
    return;
  }
  g_dbus_connection_call(m_bus, kWatcherBusName, kWatcherObjectPath,
                         kWatcherInterface, "RegisterStatusNotifierItem",
                         g_variant_new("(s)", targetName), nullptr,
                         G_DBUS_CALL_FLAGS_NONE, -1, nullptr, nullptr, nullptr);
}

void TrayIcon::onBusNameAcquired(GDBusConnection* /*connection*/,
                                 const gchar* /*name*/, gpointer userData) {
  auto* self = static_cast<TrayIcon*>(userData);
  self->m_nameAcquired = true;
  self->registerWithWatcher();
}

void TrayIcon::onWatcherAppeared(GDBusConnection* /*connection*/,
                                 const gchar* /*name*/,
                                 const gchar* /*nameOwner*/,
                                 gpointer userData) {
  auto* self = static_cast<TrayIcon*>(userData);
  self->m_watcherPresent = true;
  self->registerWithWatcher();
}

void TrayIcon::onWatcherVanished(GDBusConnection* /*connection*/,
                                 const gchar* /*name*/, gpointer userData) {
  auto* self = static_cast<TrayIcon*>(userData);
  self->m_watcherPresent = false;
}

bool TrayIcon::loadIconPng(const wxString& iconPath) {
  GError* err = nullptr;
  GdkPixbuf* pixbuf = gdk_pixbuf_new_from_file(iconPath.utf8_str(), &err);
  if (!pixbuf) {
    if (err) g_error_free(err);
    return false;
  }

  int w = gdk_pixbuf_get_width(pixbuf);
  int h = gdk_pixbuf_get_height(pixbuf);
  int channels = gdk_pixbuf_get_n_channels(pixbuf);
  int rowstride = gdk_pixbuf_get_rowstride(pixbuf);
  bool hasAlpha = gdk_pixbuf_get_has_alpha(pixbuf);
  const guchar* pixels = gdk_pixbuf_get_pixels(pixbuf);

  if (w <= 0 || h <= 0 || channels < 3 || !pixels) {
    g_object_unref(pixbuf);
    return false;
  }

  std::vector<uint8_t> argb(static_cast<size_t>(w) * h * 4);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const guchar* src = pixels + y * rowstride + x * channels;
      size_t dst = (static_cast<size_t>(y) * w + x) * 4;
      argb[dst + 0] = hasAlpha ? src[3] : 255;
      argb[dst + 1] = src[0];
      argb[dst + 2] = src[1];
      argb[dst + 3] = src[2];
    }
  }

  g_object_unref(pixbuf);
  m_iconWidth = w;
  m_iconHeight = h;
  m_iconArgb = std::move(argb);
  return true;
}

void TrayIcon::setIcon(const wxString& iconPath, const wxString& tooltip) {
  if (m_mode == Mode::StatusNotifierItem) {
    bool iconChanged = loadIconPng(iconPath);
    m_tooltip = tooltip.utf8_string();
    if (iconChanged) {
      emitSniSignal("NewIcon");
    }
    emitSniSignal("NewToolTip");
  } else if (m_mode == Mode::WxTaskBar && m_wxTray) {
    m_wxIcon = wxIcon(wxIconLocation(iconPath));
    m_wxTray->SetIcon(m_wxIcon, tooltip);
  }
}

void TrayIcon::updateMenuState() {
  if (m_mode != Mode::StatusNotifierItem || !m_bus) {
    return;
  }
  bool shown = m_isWindowShown ? m_isWindowShown() : false;
  if (shown == m_lastWindowShown) {
    return;
  }
  m_lastWindowShown = shown;
  m_menuRevision++;

  GVariantBuilder propsBuilder;
  g_variant_builder_init(&propsBuilder, G_VARIANT_TYPE("a{sv}"));
  g_variant_builder_add(&propsBuilder, "{sv}", "label",
                        g_variant_new_string(shown ? "Hide" : "Show"));

  GVariantBuilder updatedBuilder;
  g_variant_builder_init(&updatedBuilder, G_VARIANT_TYPE("a(ia{sv})"));
  g_variant_builder_add(&updatedBuilder, "(i@a{sv})", kMenuIdToggle,
                        g_variant_builder_end(&propsBuilder));

  GVariantBuilder removedBuilder;
  g_variant_builder_init(&removedBuilder, G_VARIANT_TYPE("a(ias)"));

  g_dbus_connection_emit_signal(
      m_bus, nullptr, kMenuObjectPath, kMenuInterface, "ItemsPropertiesUpdated",
      g_variant_new("(@a(ia{sv})@a(ias))",
                    g_variant_builder_end(&updatedBuilder),
                    g_variant_builder_end(&removedBuilder)),
      nullptr);
  g_dbus_connection_emit_signal(
      m_bus, nullptr, kMenuObjectPath, kMenuInterface, "LayoutUpdated",
      g_variant_new("(ui)", m_menuRevision, kMenuIdRoot), nullptr);
}

void TrayIcon::removeIcon() {
  if (m_mode == Mode::StatusNotifierItem) {
    if (m_watchId != 0) {
      g_bus_unwatch_name(m_watchId);
      m_watchId = 0;
    }
    if (m_ownNameId != 0) {
      g_bus_unown_name(m_ownNameId);
      m_ownNameId = 0;
    }
    if (m_bus) {
      if (m_sniRegId != 0) {
        g_dbus_connection_unregister_object(m_bus, m_sniRegId);
        m_sniRegId = 0;
      }
      if (m_menuRegId != 0) {
        g_dbus_connection_unregister_object(m_bus, m_menuRegId);
        m_menuRegId = 0;
      }
      g_object_unref(m_bus);
      m_bus = nullptr;
    }
    if (m_sniIntrospection) {
      g_dbus_node_info_unref(m_sniIntrospection);
      m_sniIntrospection = nullptr;
    }
    if (m_menuIntrospection) {
      g_dbus_node_info_unref(m_menuIntrospection);
      m_menuIntrospection = nullptr;
    }
    m_nameAcquired = false;
    m_watcherPresent = false;
  } else if (m_mode == Mode::WxTaskBar && m_wxTray) {
    m_wxTray->RemoveIcon();
    m_wxTray.reset();
  }
  m_mode = Mode::None;
}

wxString TrayIcon::takeActivationToken() {
  wxString token = wxString::FromUTF8(m_activationToken.c_str());
  m_activationToken.clear();
  return token;
}

void TrayIcon::emitSniSignal(const char* signalName) {
  if (!m_bus) {
    return;
  }
  g_dbus_connection_emit_signal(m_bus, nullptr, kSniObjectPath, kSniInterface,
                                signalName, nullptr, nullptr);
}

GVariant* TrayIcon::buildEmptyPixmapArray() const {
  GVariantBuilder b;
  g_variant_builder_init(&b, G_VARIANT_TYPE("a(iiay)"));
  return g_variant_builder_end(&b);
}

GVariant* TrayIcon::buildIconPixmapVariant() const {
  GVariantBuilder b;
  g_variant_builder_init(&b, G_VARIANT_TYPE("a(iiay)"));
  if (m_iconWidth > 0 && m_iconHeight > 0 && !m_iconArgb.empty()) {
    GVariant* bytes = g_variant_new_fixed_array(
        G_VARIANT_TYPE_BYTE, m_iconArgb.data(), m_iconArgb.size(), 1);
    g_variant_builder_add(&b, "(ii@ay)", m_iconWidth, m_iconHeight, bytes);
  }
  return g_variant_builder_end(&b);
}

void TrayIcon::onSniMethodCall(
    GDBusConnection* /*connection*/, const gchar* /*sender*/,
    const gchar* /*objectPath*/, const gchar* /*interfaceName*/,
    const gchar* methodName, GVariant* parameters,
    GDBusMethodInvocation* invocation, gpointer userData) {
  auto* self = static_cast<TrayIcon*>(userData);

  if (std::strcmp(methodName, "ProvideXdgActivationToken") == 0) {
    const gchar* token = nullptr;
    g_variant_get(parameters, "(&s)", &token);
    self->m_activationToken = token ? token : "";
    g_dbus_method_invocation_return_value(invocation, nullptr);
  } else if (std::strcmp(methodName, "Activate") == 0) {
    g_dbus_method_invocation_return_value(invocation, nullptr);
    if (self->m_onActivate) {
      self->m_onActivate();
    }
  } else if (std::strcmp(methodName, "SecondaryActivate") == 0 ||
             std::strcmp(methodName, "ContextMenu") == 0 ||
             std::strcmp(methodName, "Scroll") == 0) {
    g_dbus_method_invocation_return_value(invocation, nullptr);
  } else {
    g_dbus_method_invocation_return_error(
        invocation, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD,
        "Unknown method %s", methodName);
  }
}

GVariant* TrayIcon::onSniGetProperty(
    GDBusConnection* /*connection*/, const gchar* /*sender*/,
    const gchar* /*objectPath*/, const gchar* /*interfaceName*/,
    const gchar* propertyName, GError** error, gpointer userData) {
  auto* self = static_cast<TrayIcon*>(userData);

  if (std::strcmp(propertyName, "Category") == 0) {
    return g_variant_new_string("ApplicationStatus");
  }
  if (std::strcmp(propertyName, "Id") == 0) {
    return g_variant_new_string("hyperx-alpha");
  }
  if (std::strcmp(propertyName, "Title") == 0) {
    return g_variant_new_string("HyperX Cloud Alpha");
  }
  if (std::strcmp(propertyName, "Status") == 0) {
    return g_variant_new_string("Active");
  }
  if (std::strcmp(propertyName, "WindowId") == 0) {
    return g_variant_new_int32(0);
  }
  if (std::strcmp(propertyName, "IconThemePath") == 0) {
    return g_variant_new_string("");
  }
  if (std::strcmp(propertyName, "Menu") == 0) {
    return g_variant_new_object_path(kMenuObjectPath);
  }
  if (std::strcmp(propertyName, "ItemIsMenu") == 0) {
    return g_variant_new_boolean(FALSE);
  }
  if (std::strcmp(propertyName, "IconName") == 0 ||
      std::strcmp(propertyName, "OverlayIconName") == 0 ||
      std::strcmp(propertyName, "AttentionIconName") == 0 ||
      std::strcmp(propertyName, "AttentionMovieName") == 0) {
    return g_variant_new_string("");
  }
  if (std::strcmp(propertyName, "IconPixmap") == 0) {
    return self->buildIconPixmapVariant();
  }
  if (std::strcmp(propertyName, "OverlayIconPixmap") == 0 ||
      std::strcmp(propertyName, "AttentionIconPixmap") == 0) {
    return self->buildEmptyPixmapArray();
  }
  if (std::strcmp(propertyName, "ToolTip") == 0) {
    return g_variant_new("(s@a(iiay)ss)", "", self->buildEmptyPixmapArray(),
                         "HyperX Cloud Alpha", self->m_tooltip.c_str());
  }

  g_set_error(error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_PROPERTY,
              "Unknown property %s", propertyName);
  return nullptr;
}

GVariant* TrayIcon::buildMenuProperties(gint32 id, GVariant* filterProps) const {
  GVariantBuilder b;
  g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));

  if (id == kMenuIdRoot) {
    if (wantsProperty(filterProps, "children-display")) {
      g_variant_builder_add(&b, "{sv}", "children-display",
                            g_variant_new_string("submenu"));
    }
  } else if (id == kMenuIdToggle) {
    bool shown = m_isWindowShown ? m_isWindowShown() : false;
    if (wantsProperty(filterProps, "label")) {
      g_variant_builder_add(&b, "{sv}", "label",
                            g_variant_new_string(shown ? "Hide" : "Show"));
    }
    if (wantsProperty(filterProps, "enabled")) {
      g_variant_builder_add(&b, "{sv}", "enabled", g_variant_new_boolean(TRUE));
    }
    if (wantsProperty(filterProps, "visible")) {
      g_variant_builder_add(&b, "{sv}", "visible", g_variant_new_boolean(TRUE));
    }
  } else if (id == kMenuIdSeparator) {
    if (wantsProperty(filterProps, "type")) {
      g_variant_builder_add(&b, "{sv}", "type",
                            g_variant_new_string("separator"));
    }
    if (wantsProperty(filterProps, "visible")) {
      g_variant_builder_add(&b, "{sv}", "visible", g_variant_new_boolean(TRUE));
    }
  } else if (id == kMenuIdQuit) {
    if (wantsProperty(filterProps, "label")) {
      g_variant_builder_add(&b, "{sv}", "label",
                            g_variant_new_string("Quit"));
    }
    if (wantsProperty(filterProps, "enabled")) {
      g_variant_builder_add(&b, "{sv}", "enabled", g_variant_new_boolean(TRUE));
    }
    if (wantsProperty(filterProps, "visible")) {
      g_variant_builder_add(&b, "{sv}", "visible", g_variant_new_boolean(TRUE));
    }
  }

  return g_variant_builder_end(&b);
}

GVariant* TrayIcon::buildMenuLayout(gint32 parentId, gint32 recursionDepth,
                                    GVariant* filterProps) const {
  GVariant* props = buildMenuProperties(parentId, filterProps);
  GVariantBuilder children;
  g_variant_builder_init(&children, G_VARIANT_TYPE("av"));

  if (parentId == kMenuIdRoot && recursionDepth != 0) {
    const gint32 nextDepth =
        (recursionDepth < 0) ? -1 : (recursionDepth - 1);
    for (gint32 childId : {kMenuIdToggle, kMenuIdSeparator, kMenuIdQuit}) {
      GVariant* childLayout = buildMenuLayout(childId, nextDepth, filterProps);
      g_variant_builder_add(&children, "v", childLayout);
    }
  }

  return g_variant_new("(i@a{sv}@av)", parentId, props,
                       g_variant_builder_end(&children));
}

void TrayIcon::dispatchMenuClick(gint32 id) {
  if (id == kMenuIdToggle && m_onActivate) {
    m_onActivate();
  } else if (id == kMenuIdQuit && m_onQuit) {
    // Run quit asynchronously so the D-Bus reply completes before thread join
    if (wxTheApp) {
      auto quitCb = m_onQuit;
      wxTheApp->CallAfter([quitCb]() { quitCb(); });
    } else {
      m_onQuit();
    }
  }
}

void TrayIcon::onMenuMethodCall(
    GDBusConnection* /*connection*/, const gchar* /*sender*/,
    const gchar* /*objectPath*/, const gchar* /*interfaceName*/,
    const gchar* methodName, GVariant* parameters,
    GDBusMethodInvocation* invocation, gpointer userData) {
  auto* self = static_cast<TrayIcon*>(userData);

  if (std::strcmp(methodName, "GetLayout") == 0) {
    gint32 parentId = 0;
    gint32 recursionDepth = -1;
    GVariant* propNames = nullptr;
    g_variant_get(parameters, "(ii@as)", &parentId, &recursionDepth,
                  &propNames);
    GVariant* layout =
        self->buildMenuLayout(parentId, recursionDepth, propNames);
    g_variant_unref(propNames);
    g_dbus_method_invocation_return_value(
        invocation, g_variant_new("(u@(ia{sv}av))", self->m_menuRevision, layout));
  } else if (std::strcmp(methodName, "GetGroupProperties") == 0) {
    GVariant* ids = nullptr;
    GVariant* propNames = nullptr;
    g_variant_get(parameters, "(@ai@as)", &ids, &propNames);

    GVariantBuilder out;
    g_variant_builder_init(&out, G_VARIANT_TYPE("a(ia{sv})"));
    if (g_variant_n_children(ids) == 0) {
      for (gint32 id :
           {kMenuIdRoot, kMenuIdToggle, kMenuIdSeparator, kMenuIdQuit}) {
        g_variant_builder_add(&out, "(i@a{sv})", id,
                              self->buildMenuProperties(id, propNames));
      }
    } else {
      GVariantIter iter;
      gint32 id = 0;
      g_variant_iter_init(&iter, ids);
      while (g_variant_iter_next(&iter, "i", &id)) {
        g_variant_builder_add(&out, "(i@a{sv})", id,
                              self->buildMenuProperties(id, propNames));
      }
    }
    g_variant_unref(ids);
    g_variant_unref(propNames);
    g_dbus_method_invocation_return_value(
        invocation, g_variant_new("(@a(ia{sv}))", g_variant_builder_end(&out)));
  } else if (std::strcmp(methodName, "GetProperty") == 0) {
    gint32 id = 0;
    const gchar* name = nullptr;
    g_variant_get(parameters, "(i&s)", &id, &name);
    GVariant* allProps = self->buildMenuProperties(id, nullptr);
    GVariant* val = g_variant_lookup_value(allProps, name, nullptr);
    g_variant_unref(allProps);
    if (val) {
      g_dbus_method_invocation_return_value(invocation,
                                            g_variant_new("(v)", val));
      g_variant_unref(val);
    } else {
      g_dbus_method_invocation_return_error(
          invocation, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS,
          "Property %s not found for id %d", name ? name : "", id);
    }
  } else if (std::strcmp(methodName, "Event") == 0) {
    gint32 id = 0;
    const gchar* eventId = nullptr;
    GVariant* data = nullptr;
    guint32 timestamp = 0;
    g_variant_get(parameters, "(i&svu)", &id, &eventId, &data, &timestamp);
    bool clicked = (eventId && std::strcmp(eventId, "clicked") == 0);
    if (data) g_variant_unref(data);
    g_dbus_method_invocation_return_value(invocation, nullptr);
    if (clicked) {
      self->dispatchMenuClick(id);
    }
  } else if (std::strcmp(methodName, "EventGroup") == 0) {
    GVariant* events = nullptr;
    g_variant_get(parameters, "(@a(isvu))", &events);
    std::vector<gint32> clickedIds;
    GVariantIter iter;
    gint32 id = 0;
    const gchar* eventId = nullptr;
    GVariant* data = nullptr;
    guint32 timestamp = 0;
    g_variant_iter_init(&iter, events);
    while (g_variant_iter_next(&iter, "(i&svu)", &id, &eventId, &data,
                               &timestamp)) {
      if (eventId && std::strcmp(eventId, "clicked") == 0) {
        clickedIds.push_back(id);
      }
      if (data) g_variant_unref(data);
    }
    g_variant_unref(events);

    GVariantBuilder errs;
    g_variant_builder_init(&errs, G_VARIANT_TYPE("ai"));
    g_dbus_method_invocation_return_value(
        invocation, g_variant_new("(@ai)", g_variant_builder_end(&errs)));
    for (gint32 clickedId : clickedIds) {
      self->dispatchMenuClick(clickedId);
    }
  } else if (std::strcmp(methodName, "AboutToShow") == 0) {
    gint32 id = 0;
    g_variant_get(parameters, "(i)", &id);
    bool shown = self->m_isWindowShown ? self->m_isWindowShown() : false;
    bool needUpdate = (id == kMenuIdRoot && shown != self->m_lastWindowShown);
    if (needUpdate) {
      self->updateMenuState();
    }
    g_dbus_method_invocation_return_value(
        invocation, g_variant_new("(b)", needUpdate ? TRUE : FALSE));
  } else if (std::strcmp(methodName, "AboutToShowGroup") == 0) {
    GVariant* ids = nullptr;
    g_variant_get(parameters, "(@ai)", &ids);
    bool shown = self->m_isWindowShown ? self->m_isWindowShown() : false;
    bool changed = (shown != self->m_lastWindowShown);
    if (changed) {
      self->updateMenuState();
    }
    GVariantBuilder updates;
    GVariantBuilder errs;
    g_variant_builder_init(&updates, G_VARIANT_TYPE("ai"));
    g_variant_builder_init(&errs, G_VARIANT_TYPE("ai"));
    GVariantIter iter;
    gint32 id = 0;
    g_variant_iter_init(&iter, ids);
    while (g_variant_iter_next(&iter, "i", &id)) {
      if (changed && id == kMenuIdRoot) {
        g_variant_builder_add(&updates, "i", id);
      }
    }
    g_variant_unref(ids);
    g_dbus_method_invocation_return_value(
        invocation, g_variant_new("(@ai@ai)", g_variant_builder_end(&updates),
                                  g_variant_builder_end(&errs)));
  } else {
    g_dbus_method_invocation_return_error(
        invocation, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD,
        "Unknown method %s", methodName);
  }
}

GVariant* TrayIcon::onMenuGetProperty(
    GDBusConnection* /*connection*/, const gchar* /*sender*/,
    const gchar* /*objectPath*/, const gchar* /*interfaceName*/,
    const gchar* propertyName, GError** error, gpointer /*userData*/) {
  if (std::strcmp(propertyName, "Version") == 0) {
    return g_variant_new_uint32(3);
  }
  if (std::strcmp(propertyName, "TextDirection") == 0) {
    return g_variant_new_string("ltr");
  }
  if (std::strcmp(propertyName, "Status") == 0) {
    return g_variant_new_string("normal");
  }
  if (std::strcmp(propertyName, "IconThemePath") == 0) {
    const gchar* emptyStrv[] = {nullptr};
    return g_variant_new_strv(emptyStrv, 0);
  }
  g_set_error(error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_PROPERTY,
              "Unknown property %s", propertyName);
  return nullptr;
}
