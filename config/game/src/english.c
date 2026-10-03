/*
 * English frequency tables, so practice goes where typing actually goes.
 *
 * Every figure here is approximate. They come from published corpus counts
 * and are only used as weights, so a few tenths of a percent either way
 * changes nothing you'd notice.
 *
 * SPDX-License-Identifier: MIT
 */

#include "english.h"

/* Colemak-DH, by hand. The home row (A R S T, N E I O) comes first, then the
   rest of that hand's letters, commonest first. */
const char english_left_order[] = "ARSTDCWFGPBVXQZ";
const char english_right_order[] = "NEIOHLUMYKJ";

/* Letter frequency in running English text, in hundredths of a percent
   (the usual Lewand table). */
const uint16_t english_letter_freq[26] = {
    817, 149, 278, 425, 1270, 223, 202, 609, 697, 15, 77,  403, 241,
    675, 751, 193, 10,  599, 633,  906, 276, 98,  236, 15, 197, 7,
};

/* The fifty commonest letter pairs, in hundredths of a percent. From Peter
   Norvig's count over the Google Books corpus ("English Letter Frequency
   Counts: Mayzner Revisited", 2012). */
const struct game_gram english_bigrams[] = {
    {"TH", 356}, {"HE", 307}, {"IN", 243}, {"ER", 205}, {"AN", 199}, {"RE", 185},
    {"ON", 176}, {"AT", 149}, {"EN", 145}, {"ND", 135}, {"TI", 134}, {"ES", 134},
    {"OR", 128}, {"TE", 120}, {"OF", 117}, {"ED", 117}, {"IS", 113}, {"IT", 112},
    {"AL", 109}, {"AR", 107}, {"ST", 105}, {"TO", 104}, {"NT", 104}, {"NG", 95},
    {"SE", 93},  {"HA", 93},  {"AS", 87},  {"OU", 87},  {"IO", 83},  {"LE", 83},
    {"VE", 83},  {"CO", 79},  {"ME", 79},  {"DE", 76},  {"HI", 76},  {"RI", 73},
    {"RO", 73},  {"IC", 70},  {"NE", 69},  {"EA", 69},  {"RA", 69},  {"CE", 65},
    {"LI", 62},  {"CH", 60},  {"LL", 58},  {"BE", 58},  {"MA", 57},  {"SI", 55},
    {"OM", 55},  {"UR", 54},
};
const int english_bigram_count = sizeof(english_bigrams) / sizeof(english_bigrams[0]);

/* Common letter triples, weighted roughly as in the same kind of count. Only
   ones that sit inside a word: the corpus favourites that straddle a space,
   like NTH and ETH, are left out because nobody types them as a unit. */
const struct game_gram english_trigrams[] = {
    {"THE", 181}, {"AND", 73}, {"ING", 72}, {"ION", 42}, {"ENT", 42}, {"HER", 36},
    {"FOR", 34},  {"THA", 33}, {"INT", 32}, {"ERE", 31}, {"TIO", 31}, {"TER", 30},
    {"EST", 28},  {"ERS", 28}, {"ATI", 26}, {"HAT", 26}, {"ATE", 25}, {"ALL", 25},
    {"VER", 24},  {"HIS", 24}, {"ITH", 21}, {"RES", 21}, {"ONS", 20}, {"NCE", 19},
    {"MEN", 18},  {"CON", 18}, {"PRO", 17}, {"ARE", 17}, {"WAS", 16}, {"NOT", 16},
    {"OUR", 15},  {"ONE", 15}, {"EAR", 14}, {"OUT", 13}, {"STA", 13}, {"TED", 13},
    {"ITI", 12},  {"ESS", 12}, {"IVE", 12}, {"OME", 11},
};
const int english_trigram_count = sizeof(english_trigrams) / sizeof(english_trigrams[0]);

/* The hundred commonest written word forms, longest seven letters, roughly in
   rank order (Norvig's Google Books top fifty, then the usual common-word
   lists). "A" and "I" are left out: a one-letter word is just Letters mode.
   Weighted 3000 / (rank + 3), a softened Zipf curve, so THE turns up often
   without crowding everything else out. */
const struct game_gram english_words[] = {
    {"THE", 1000}, {"OF", 750}, {"AND", 600}, {"TO", 500}, {"IN", 428},
    {"IS", 375}, {"THAT", 333}, {"FOR", 300}, {"IT", 272}, {"AS", 250},
    {"WAS", 230}, {"WITH", 214}, {"BE", 200}, {"BY", 187}, {"ON", 176},
    {"NOT", 166}, {"HE", 157}, {"THIS", 150}, {"ARE", 142}, {"OR", 136},
    {"HIS", 130}, {"FROM", 125}, {"AT", 120}, {"WHICH", 115}, {"BUT", 111},
    {"HAVE", 107}, {"AN", 103}, {"HAD", 100}, {"THEY", 96}, {"YOU", 93},
    {"WERE", 90}, {"THEIR", 88}, {"ONE", 85}, {"ALL", 83}, {"WE", 81}, {"CAN", 78},
    {"HER", 76}, {"HAS", 75}, {"THERE", 73}, {"BEEN", 71}, {"IF", 69},
    {"MORE", 68}, {"WHEN", 66}, {"WILL", 65}, {"WOULD", 63}, {"WHO", 62},
    {"SO", 61}, {"NO", 60}, {"OUT", 58}, {"UP", 57}, {"SAID", 56}, {"WHAT", 55},
    {"ABOUT", 54}, {"ITS", 53}, {"INTO", 52}, {"THAN", 51}, {"THEM", 50},
    {"ONLY", 50}, {"SOME", 49}, {"COULD", 48}, {"TIME", 47}, {"THESE", 46},
    {"TWO", 46}, {"MAY", 45}, {"THEN", 44}, {"DO", 44}, {"FIRST", 43}, {"ANY", 42},
    {"MY", 42}, {"NOW", 41}, {"SUCH", 41}, {"LIKE", 40}, {"OUR", 40}, {"OVER", 39},
    {"MAN", 38}, {"ME", 38}, {"EVEN", 37}, {"MOST", 37}, {"MADE", 37},
    {"AFTER", 36}, {"ALSO", 36}, {"DID", 35}, {"MANY", 35}, {"BEFORE", 34},
    {"MUST", 34}, {"THROUGH", 34}, {"BACK", 33}, {"YEARS", 33}, {"WHERE", 32},
    {"MUCH", 32}, {"YOUR", 32}, {"WAY", 31}, {"WELL", 31}, {"DOWN", 31},
    {"SHOULD", 30}, {"BECAUSE", 30}, {"EACH", 30}, {"JUST", 30}, {"GET", 29},
    {"GO", 29},
};
const int english_word_count = sizeof(english_words) / sizeof(english_words[0]);
