#include "tray/SystemTray.hpp"

#include <gtk/gtk.h>
#include <gtk/deprecated/gtkstatusicon.h>

// shortcut: GtkStatusIcon deprecated in GTK3.24/removed in GTK4, upgrade when porting to GTK4/AyatanaAppIndicator
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"

#include <atomic>
#include <thread>
#include <utility>

namespace resona::tray {

struct SystemTray::Impl {
    explicit Impl(std::function<void(Action)> action)
        : onAction(std::move(action)), loop(g_main_loop_new(nullptr, FALSE)) {}

    ~Impl() {
        if (loop) g_main_loop_unref(loop);
    }

    void run() {
        if (!gtk_init_check(nullptr, nullptr)) return;

        GtkStatusIcon* icon = gtk_status_icon_new_from_icon_name("omnitrix-player");
        gtk_status_icon_set_tooltip_text(icon, "Lumia Metro Music Player");
        gtk_status_icon_set_visible(icon, TRUE);

        menu = gtk_menu_new();
        g_object_ref_sink(menu);

        GtkWidget* mini = gtk_menu_item_new_with_label("Open Mini-Player");
        GtkWidget* toggle = gtk_menu_item_new_with_label("Show / Hide Window");
        GtkWidget* sep1 = gtk_separator_menu_item_new();
        GtkWidget* playPause = gtk_menu_item_new_with_label("Play / Pause");
        GtkWidget* next = gtk_menu_item_new_with_label("Next Track");
        GtkWidget* prev = gtk_menu_item_new_with_label("Previous Track");
        GtkWidget* sep2 = gtk_separator_menu_item_new();
        GtkWidget* quit = gtk_menu_item_new_with_label("Quit");

        g_signal_connect(mini, "activate", G_CALLBACK(onMini), this);
        g_signal_connect(toggle, "activate", G_CALLBACK(onToggle), this);
        g_signal_connect(playPause, "activate", G_CALLBACK(onPlayPause), this);
        g_signal_connect(next, "activate", G_CALLBACK(onNext), this);
        g_signal_connect(prev, "activate", G_CALLBACK(onPrev), this);
        g_signal_connect(quit, "activate", G_CALLBACK(onQuit), this);

        gtk_menu_shell_append(GTK_MENU_SHELL(menu), mini);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), toggle);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), sep1);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), playPause);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), next);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), prev);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), sep2);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), quit);
        gtk_widget_show_all(menu);

        g_signal_connect(icon, "activate", G_CALLBACK(onActivate), this);
        g_signal_connect(icon, "popup-menu", G_CALLBACK(onPopupMenu), this);

        if (stopRequested.load()) {
            gtk_widget_destroy(menu);
            g_object_unref(icon);
            g_object_unref(menu);
            menu = nullptr;
            return;
        }
        g_main_loop_run(loop);

        gtk_widget_destroy(menu);
        g_object_unref(icon);
        g_object_unref(menu);
        menu = nullptr;
    }

    static void onActivate(GtkStatusIcon*, gpointer data) {
        auto* self = static_cast<Impl*>(data);
        if (self->onAction) self->onAction(Action::OpenMiniPlayer);
    }

    static void onPopupMenu(GtkStatusIcon* icon, guint button, guint32 activate_time, gpointer data) {
        auto* self = static_cast<Impl*>(data);
        if (!self->menu) return;
        gtk_menu_popup(GTK_MENU(self->menu), nullptr, nullptr,
                       gtk_status_icon_position_menu, icon, button, activate_time);
    }

    static void onMini(GtkMenuItem*, gpointer data) {
        auto* self = static_cast<Impl*>(data);
        if (self->onAction) self->onAction(Action::OpenMiniPlayer);
    }

    static void onToggle(GtkMenuItem*, gpointer data) {
        auto* self = static_cast<Impl*>(data);
        if (self->onAction) self->onAction(Action::ToggleWindow);
    }

    static void onPlayPause(GtkMenuItem*, gpointer data) {
        auto* self = static_cast<Impl*>(data);
        if (self->onAction) self->onAction(Action::PlayPause);
    }

    static void onNext(GtkMenuItem*, gpointer data) {
        auto* self = static_cast<Impl*>(data);
        if (self->onAction) self->onAction(Action::NextTrack);
    }

    static void onPrev(GtkMenuItem*, gpointer data) {
        auto* self = static_cast<Impl*>(data);
        if (self->onAction) self->onAction(Action::PrevTrack);
    }

    static void onQuit(GtkMenuItem*, gpointer data) {
        auto* self = static_cast<Impl*>(data);
        if (self->onAction) self->onAction(Action::Quit);
    }

    std::function<void(Action)> onAction;
    GMainLoop* loop = nullptr;
    GtkWidget* menu = nullptr;
    std::atomic<bool> stopRequested{false};
    std::thread thread;
};

SystemTray::SystemTray(std::function<void(Action)> onAction)
    : impl_(std::make_unique<Impl>(std::move(onAction))) {
    impl_->thread = std::thread([impl = impl_.get()] { impl->run(); });
}

SystemTray::~SystemTray() {
    stop();
}

void SystemTray::stop() {
    impl_->stopRequested.store(true);
    if (impl_->loop) g_main_loop_quit(impl_->loop);
    if (impl_->thread.joinable()) impl_->thread.join();
}

}  // namespace resona::tray
