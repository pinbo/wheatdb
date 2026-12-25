#pragma once

#include <QString>

// Column filter. Plain text matches anywhere in the cell, ignoring case. Also:
//   >80  >=80  <80  <=80  80..95   numbers
//   =text  !=text                  exact match, does not contain
//   =  !=                          blank, not blank
//   TAM | Jagger                   either one
bool matchesFilter(const QString &cell, const QString &filter);
