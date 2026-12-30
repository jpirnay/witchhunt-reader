#pragma once
// Host stand-in for the generated I18n: the one text a screen without room asks for.
enum class StrId { STR_DICT_LOW_MEMORY };
#define tr(id) (StrId::id == StrId::STR_DICT_LOW_MEMORY ? "Not enough memory" : "")
