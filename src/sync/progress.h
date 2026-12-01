#ifndef PROGRESS_H
#define PROGRESS_H

#include <QPromise>
#include <QString>

#include <algorithm>
#include <functional>

namespace FolderSync::detail {

// A job's progress in bytes (or byte-like units) in the int range of a progress bar.
class Progress
{
public:
    template<typename T>
    explicit Progress(QPromise<T> &promise)
        : m_setRange([&promise](int minimum, int maximum) { promise.setProgressRange(minimum, maximum); })
        , m_report([&promise](int value, const QString &text) { promise.setProgressValueAndText(value, text); })
    {}

    void indeterminate(const QString &text)
    {
        m_setRange(0, 0);
        m_report(0, text);
    }
    void begin(qint64 total)
    {
        m_total = std::max<qint64>(total, 1);
        m_scale = std::max<qint64>(1, m_total / 1000000);
        m_done = 0;
        m_setRange(0, int(m_total / m_scale));
    }
    void add(qint64 units) { m_done += units; }
    void show(const QString &text) { m_report(int(std::min(m_done, m_total) / m_scale), text); }

private:
    std::function<void(int, int)> m_setRange;
    std::function<void(int, const QString &)> m_report;
    qint64 m_total = 1;
    qint64 m_scale = 1;
    qint64 m_done = 0;
};

} // namespace FolderSync::detail

#endif // PROGRESS_H
