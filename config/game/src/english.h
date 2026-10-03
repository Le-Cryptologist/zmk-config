/*
 * What the prompts are made of: how often English uses each letter, letter
 * pair, letter triple and word. Internal to the engine.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef TOTEM_GAME_ENGLISH_H
#define TOTEM_GAME_ENGLISH_H

#include <stdint.h>

struct game_gram {
    char s[8];  /* uppercase */
    uint16_t w; /* relative weight; only the ratios matter */
};

/* Each hand's letters, home row first and the rest in frequency order. The
   game opens them up in this order, so you meet the ones you type most first. */
extern const char english_left_order[];
extern const char english_right_order[];

/* Per-letter weight, indexed by letter - 'A'. */
extern const uint16_t english_letter_freq[26];

/* Each list is in rank order, commonest first, and counted inside words. */
extern const struct game_gram english_bigrams[];
extern const int english_bigram_count;
extern const struct game_gram english_trigrams[];
extern const int english_trigram_count;
extern const struct game_gram english_words[];
extern const int english_word_count;

/* Pairs and triples typed with one hand alone, [0] left and [1] right. */
#define ENGLISH_HAND_GRAMS 24
extern const struct game_gram english_hand_bigrams[2][ENGLISH_HAND_GRAMS];
extern const struct game_gram english_hand_trigrams[2][ENGLISH_HAND_GRAMS];

#endif /* TOTEM_GAME_ENGLISH_H */
