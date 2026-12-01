#ifndef TEXTORDER_H
#define TEXTORDER_H

#include <QString>

// Sorting texts for the user: case ignored (tag lists).
inline bool lessCaseInsensitive(const QString &a, const QString &b)
{
    return QString::compare(a, b, Qt::CaseInsensitive) < 0;
}

#endif // TEXTORDER_H
