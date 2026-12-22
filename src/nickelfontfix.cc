// NickelFontFix v0.3 -- show Chinese text in Kobo's reading-screen labels (chapter bar, book
// title / page footer) with Kobo's own Chinese font, even when the UI language is English.
// For the Kobo Clara BW (firmware 4.46.x). NOT yet run on a device when this was written.
//
// Why: with an English UI, those labels use a Latin font and fill missing Chinese characters from
// Japanese fonts, which lack many Simplified characters (e.g. 华). Kobo's Chinese UI languages use
// the font "AR UDJingxihei" (stylesheet alias "Sans-SerifZH-Simplified"), which covers both
// Simplified and Traditional.
//
// What this does: when a label in the reading screen paints text that contains Chinese characters,
// it gets the stylesheet rule  font-family: Sans-SerifZH-Simplified;  (a rule on the widget itself
// wins over the application stylesheet). If the label later shows text without Chinese characters,
// its original stylesheet is put back. (v0.1/v0.2 changed the "localeName" property instead; on a
// real device that did not change the font, so it was dropped.)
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
#include <time.h>

#include <NickelHook.h>

#ifndef NH_VERSION
#define NH_VERSION "dev"
#endif
#define NFF_VER "v0.3"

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

// The font rule we put on a label that contains Chinese text. "Sans-SerifZH-Simplified" is the
// alias Kobo itself registers for its Chinese font (AR UDJingxihei); it is the exact family name
// Nickel's own stylesheet uses for the Chinese UI languages.
static const char NFF_RULE[] = "font-family: Sans-SerifZH-Simplified;";

QString nff_with_rule(const QString &orig) {
    if (orig.trimmed().isEmpty()) return QString::fromLatin1(NFF_RULE);
    if (orig.contains(QLatin1Char('{'))) return orig + QString::fromLatin1(" *{") + QLatin1String(NFF_RULE) + QLatin1String("}");
    return orig + QString::fromLatin1("; ") + QLatin1String(NFF_RULE);
}

// Fix every label under the reading-screen part; returns the number of widgets changed.
int nff_fix_view(QWidget *root) {
    static int logged = 0;
    int changed = 0;
    const QList<QWidget *> all = root->findChildren<QWidget *>();
    for (int i = 0; i < all.size(); ++i) {
        QWidget *w = all[i];
        if (!w->isVisible()) continue;
        QString text;
        if (!nff_candidate(w, &text)) continue;
        const bool han   = nff_has_han(text.utf16(), text.size());
        const bool fixed = w->property("nffOrigSS").isValid();
        if (han == fixed) continue;
        if (han) {
            w->setProperty("nffOrigSS", w->styleSheet());
            w->setStyleSheet(nff_with_rule(w->styleSheet()));
        } else {
            const QString orig = w->property("nffOrigSS").toString();
            w->setProperty("nffOrigSS", QVariant());
            w->setStyleSheet(orig);
        }
        w->updateGeometry();
        w->update();
        ++changed;
        if (logged < 12) {
            ++logged;
            nh_log("font fix: %s '%s' %s", w->metaObject()->className(), qPrintable(w->objectName()),
                   han ? "-> Chinese font" : "-> restored");
        }
    }
    return changed;
}

class NffFilter : public QObject {
public:
    NffFilter() : QObject(0), m_timer(0), m_last(0) {}

    virtual bool eventFilter(QObject *o, QEvent *ev) {
        if (ev->type() != QEvent::Paint || m_timer || !o->isWidgetType()) return false;
        QWidget *w = static_cast<QWidget *>(o);
        QString text;
        if (!nff_candidate(w, &text)) return false;
        const bool han = nff_has_han(text.utf16(), text.size());
        if (han == w->property("nffOrigSS").isValid()) return false;      // already in the right state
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
        if (e->timerId() != m_timer) return;
        killTimer(m_timer);
        m_timer = 0;
        if (m_view) nff_fix_view(m_view);
    }

private:
    int               m_timer;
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
    app->installEventFilter(new NffFilter());               // no parent: lives as long as the app
    nh_log("NickelFontFix " NFF_VER " active");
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
