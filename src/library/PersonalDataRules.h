#pragma once

#include <QChar>
#include <QString>

// Limits and character rules for personal data the user types in. The models
// apply them when data is written and BackupArchive applies the same rules when
// an archive is validated, so a library the app accepted always exports.
namespace PersonalDataRules {
constexpr int kMaxManualTitleLength = 200;
constexpr int kMaxManualArguments = 256;
constexpr int kMaxFilterNameLength = 100;
constexpr int kMaxSavedFilters = 500;
constexpr int kMaxGameNoteLength = 8192;
// Library sort modes: title, recent, playtime, rating, popularity, installed, size. Keep in step
// with AppSettings' sort-mode names and the QML sort cycle.
constexpr int kSortModeCount = 7;
// A saved filter records the multi-select source chips, so it stores a list of source names.
constexpr int kMaxSavedFilterSources = 64;

inline bool hasControlCharacters(const QString& value) {
  for (const QChar character : value) {
    if (character.category() == QChar::Other_Control) {
      return true;
    }
  }
  return false;
}

inline bool hasDisallowedNoteControlCharacters(const QString& value) {
  for (const QChar character : value) {
    if (character == QLatin1Char('\n') || character == QLatin1Char('\t')) continue;
    if (character == QChar::Null || character.category() == QChar::Other_Control) {
      return true;
    }
  }
  return false;
}
}  // namespace PersonalDataRules
