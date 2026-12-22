// NickelFontFix v0.2 -- show Chinese text in Kobo's reading-screen labels (chapter bar, book
// title / page footer) with Kobo's own Chinese font, even when the UI language is English.
// For the Kobo Clara BW (firmware 4.46.x). NOT yet run on a device when this was written.
//
// Why: Nickel chooses the font of those labels from the *UI language* through stylesheet rules
// such as
//     #caption[localeName="zh"] { font-family: Sans-SerifZH-Simplified, sans-serif; }
// ("Sans-SerifZH-Simplified" is an alias for the font "AR UDJingxihei"). With an English UI the
// property is not "zh", so Chinese text falls back to Japanese fonts, which lack many
// Simplified characters (e.g. 华).
//
// What this does: when a label inside the reading view paints text that contains Chinese
// characters, it sets that label's "localeName" property to "zh" and re-polishes the widget, so
// Nickel's own stylesheet picks the Chinese font. If the label later shows text without
// Chinese characters, the original value is put back.
//
// Safety design:
//   * No libnickel symbols are used at all (nothing to hook, nothing that can be missing).
//   * No touch handling. The trigger is only the paint of a label (observed, never consumed).
//   * Only display properties of labels inside the "ReadingView" are changed.
//   * NEVER writes to /mnt/onboard. Diagnostics go to syslog only (nh_log).
//   * NickelHook failsafe, and an uninstall flag: create an empty file named
//     nickelfontfix_uninstall in the root of the KOBOeReader drive and restart the Kobo.

#include <QApplication>
#include <QCoreApplication>
#include <QEvent>
#include <QLabel>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QStyle>
#include <QThread>
#include <QTimerEvent>
#include <QVariant>
#include <QWidget>

#include <string.h>
#include <unistd.h>
#include <time.h>

#include <NickelHook.h>

#ifndef NH_VERSION
#define NH_VERSION "dev"
#endif
#define NFF_VER "v0.2"

// true if the text contains at least one Han (CJK ideograph) character
static bool nff_has_han(const unsigned short *s, int n) {
    for (int i = 0; i < n; ++i) {
        const unsigned c = s[i];
        if ((c >= 0x4E00 && c <= 0x9FFF) || (c >= 0x3400 && c <= 0x4DBF) || (c >= 0xF900 && c <= 0xFAFF))
            return true;
    }
    return false;
}

#ifndef NFF_HOST_TEST

bool g_nff_debug = false;   // set by the flag file /mnt/onboard/nickelfontfix_debug (read only)

namespace {

long long nff_ms() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
}

// A label we care about: a QLabel, or a class that looks like one, with a readable "text".
bool nff_candidate(QWidget *w, QString *text) {
    const char *cn = w->metaObject()->className();
    if (!qobject_cast<QLabel *>(w) && !strstr(cn, "Label") && !strstr(cn, "Header") && !strstr(cn, "Caption"))
        return false;
    const QVariant tv = w->property("text");
    if (!tv.isValid() || tv.type() != QVariant::String) return false;
    *text = tv.toString();
    return true;
}

// The reading-screen part a widget belongs to: the ReadingView itself, or any ancestor whose
// class name contains "Reading" (e.g. a footer / header widget that is not a child of the view).
QWidget *nff_reading_view_of(QWidget *w) {
    for (QWidget *p = w; p; p = p->parentWidget())
        if (p->objectName() == QLatin1String("ReadingView") || strstr(p->metaObject()->className(), "Reading"))
            return p;
    return 0;
}

// Fix every label under the reading view; returns the number of widgets changed.
int nff_fix_view(QWidget *root) {
    static int logged = 0;
    int changed = 0;
    const QList<QWidget *> all = root->findChildren<QWidget *>();
    for (int i = 0; i < all.size(); ++i) {
        QWidget *w = all[i];
        if (!w->isVisible()) continue;
        QString text;
        if (!nff_candidate(w, &text)) continue;
        const bool han = nff_has_han(text.utf16(), text.size());

        const QVariant cur  = w->property("localeName");
        const QVariant orig = w->property("nffOrigLocale");
        QVariant want;
        if (han) {
            want = QVariant(QString::fromLatin1("zh"));
        } else if (orig.isValid()) {                      // put back what Nickel had set
            want = (orig.toString() == QLatin1String("-")) ? QVariant() : orig;
        } else {
            continue;
        }
        if (cur == want || (!cur.isValid() && !want.isValid())) continue;
        if (!orig.isValid())
            w->setProperty("nffOrigLocale", cur.isValid() ? cur : QVariant(QString::fromLatin1("-")));
        w->setProperty("localeName", want);
        QStyle *st = w->style();
        st->unpolish(w);
        st->polish(w);
        w->updateGeometry();
        w->update();
        ++changed;
        if (logged < 12) {
            ++logged;
            nh_log("font fix: %s '%s' localeName %s -> %s", w->metaObject()->className(),
                   qPrintable(w->objectName()),
                   cur.isValid() ? qPrintable(cur.toString()) : "(unset)",
                   want.isValid() ? qPrintable(want.toString()) : "(restored unset)");
        }
    }
    return changed;
}

class NffFilter : public QObject {
public:
    NffFilter() : QObject(0), m_timer(0), m_dbgTimer(0), m_last(0) {}

    virtual bool eventFilter(QObject *o, QEvent *ev) {
        if (ev->type() != QEvent::Paint || !o->isWidgetType()) return false;
        QWidget *w = static_cast<QWidget *>(o);
        QString text;
        if (g_nff_debug && !w->property("nffDbg").isValid() && nff_candidate(w, &text) &&
            nff_has_han(text.utf16(), text.size())) {
            // diagnostic: remember it, mark it on screen shortly (inverted = would be fixed,
            // thick border = Chinese text outside the reading screen)
            w->setProperty("nffDbg", 1);
            m_dbg.append(QPointer<QWidget>(w));
            if (!m_dbgTimer) m_dbgTimer = startTimer(60);
        }
        if (m_timer) return false;
        if (!nff_candidate(w, &text)) return false;
        const bool han = nff_has_han(text.utf16(), text.size());
        const QVariant cur = w->property("localeName");
        const bool needs = han ? !(cur.isValid() && cur.toString() == QLatin1String("zh"))
                               : w->property("nffOrigLocale").isValid();   // restore after Chinese text
        if (!needs) return false;
        QWidget *rv = nff_reading_view_of(w);
        if (!rv) return false;
        const long long now = nff_ms();
        if (now - m_last < 150) return false;             // never loop on a label Nickel keeps resetting
        m_last = now;
        m_view = rv;
        m_timer = startTimer(30);                           // apply outside the paint event
        return false;                                       // never consume anything
    }

protected:
    virtual void timerEvent(QTimerEvent *e) {
        if (e->timerId() == m_dbgTimer) {
            killTimer(m_dbgTimer);
            m_dbgTimer = 0;
            for (int i = 0; i < m_dbg.size(); ++i) {
                QWidget *w = m_dbg[i];
                if (!w) continue;
                QString chain;
                for (QWidget *p = w; p; p = p->parentWidget())
                    chain += QString::fromLatin1("%1(%2)<").arg(QLatin1String(p->metaObject()->className()), p->objectName());
                nh_log("debug: Han label %s", qPrintable(chain));
                w->setStyleSheet(nff_reading_view_of(w)
                    ? QString::fromLatin1("background-color: black; color: white;")
                    : QString::fromLatin1("border: 4px solid black;"));
            }
            m_dbg.clear();
            return;
        }
        if (e->timerId() != m_timer) return;
        killTimer(m_timer);
        m_timer = 0;
        if (m_view) nff_fix_view(m_view);
    }

private:
    int               m_timer;
    int               m_dbgTimer;
    QList<QPointer<QWidget> > m_dbg;
    long long         m_last;
    QPointer<QWidget> m_view;
};

} // namespace

static int nff_init() {
    QCoreApplication *app = QCoreApplication::instance();
    if (!app || QThread::currentThread() != app->thread() || !qobject_cast<QApplication *>(app)) {
        nh_log("inactive: no QApplication on the main thread yet");
        return 0;
    }
    g_nff_debug = (access("/mnt/onboard/nickelfontfix_debug", F_OK) == 0);   // read only
    app->installEventFilter(new NffFilter());               // no parent: lives as long as the app
    nh_log("NickelFontFix " NFF_VER " active%s", g_nff_debug ? " (debug)" : "");
    return 0;
}

static struct nh_info NickelFontFixInfo = {
    .name            = "NickelFontFix",
    .desc            = "Chinese text in the reading header/footer uses Kobo's Chinese font in an English UI.",
    .uninstall_flag  = "/mnt/onboard/nickelfontfix_uninstall",   // create this empty file, restart
    .uninstall_xflag = NULL,
    .failsafe_delay  = 30,
};

NickelHook(
    .init = &nff_init,
    .info = &NickelFontFixInfo,
)

#else  // NFF_HOST_TEST ------------------------------------------------------------------

#include <assert.h>
#include <stdio.h>

int main() {
    const unsigned short simp[] = {0x4F59, 0x534E, 0x4F5C};      // 余华作
    const unsigned short trad[] = {0x9918, 0x83EF, 0x4F5C};      // 餘華作
    const unsigned short latin[] = {'P','a','g','e',' ','1'};
    const unsigned short kana[] = {0x3053, 0x3093, 0x306B};
    const unsigned short mixed[] = {'A', ' ', 0x534E};
    assert(nff_has_han(simp, 3) && nff_has_han(trad, 3) && nff_has_han(mixed, 3));
    assert(!nff_has_han(latin, 6) && !nff_has_han(kana, 3) && !nff_has_han(simp, 0));
    printf("all host tests passed\n");
    return 0;
}

#endif
