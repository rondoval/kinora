/* SPDX-License-Identifier: MPL-2.0 */
/*
 * languages.c - which of a film's languages the viewer prefers (languages.h).
 */
#include <ctype.h>
#include <string.h>

#include "languages.h"

#define CODE_SIZE 8 /* a language's code with its NUL: "eng", "pt"; a longer one is cut, as no code is that long */

/* A language's codes */
struct language
{
	char two[3];           /* ISO 639-1 */
	char terminologic[4];  /* ISO 639-2/T, as MP4 writes it */
	char bibliographic[4]; /* ISO 639-2/B, as Matroska writes it; different from /T for twenty languages */
};

/* The 183 languages that have an ISO 639-1 code (from the iso-codes project's ISO 639-2 data) */
static const struct language languages[] = {
    {"aa", "aar", "aar"}, {"ab", "abk", "abk"}, {"ae", "ave", "ave"}, {"af", "afr", "afr"}, {"ak", "aka", "aka"},
    {"am", "amh", "amh"}, {"an", "arg", "arg"}, {"ar", "ara", "ara"}, {"as", "asm", "asm"}, {"av", "ava", "ava"},
    {"ay", "aym", "aym"}, {"az", "aze", "aze"}, {"ba", "bak", "bak"}, {"be", "bel", "bel"}, {"bg", "bul", "bul"},
    {"bi", "bis", "bis"}, {"bm", "bam", "bam"}, {"bn", "ben", "ben"}, {"bo", "bod", "tib"}, {"br", "bre", "bre"},
    {"bs", "bos", "bos"}, {"ca", "cat", "cat"}, {"ce", "che", "che"}, {"ch", "cha", "cha"}, {"co", "cos", "cos"},
    {"cr", "cre", "cre"}, {"cs", "ces", "cze"}, {"cu", "chu", "chu"}, {"cv", "chv", "chv"}, {"cy", "cym", "wel"},
    {"da", "dan", "dan"}, {"de", "deu", "ger"}, {"dv", "div", "div"}, {"dz", "dzo", "dzo"}, {"ee", "ewe", "ewe"},
    {"el", "ell", "gre"}, {"en", "eng", "eng"}, {"eo", "epo", "epo"}, {"es", "spa", "spa"}, {"et", "est", "est"},
    {"eu", "eus", "baq"}, {"fa", "fas", "per"}, {"ff", "ful", "ful"}, {"fi", "fin", "fin"}, {"fj", "fij", "fij"},
    {"fo", "fao", "fao"}, {"fr", "fra", "fre"}, {"fy", "fry", "fry"}, {"ga", "gle", "gle"}, {"gd", "gla", "gla"},
    {"gl", "glg", "glg"}, {"gn", "grn", "grn"}, {"gu", "guj", "guj"}, {"gv", "glv", "glv"}, {"ha", "hau", "hau"},
    {"he", "heb", "heb"}, {"hi", "hin", "hin"}, {"ho", "hmo", "hmo"}, {"hr", "hrv", "hrv"}, {"ht", "hat", "hat"},
    {"hu", "hun", "hun"}, {"hy", "hye", "arm"}, {"hz", "her", "her"}, {"ia", "ina", "ina"}, {"id", "ind", "ind"},
    {"ie", "ile", "ile"}, {"ig", "ibo", "ibo"}, {"ii", "iii", "iii"}, {"ik", "ipk", "ipk"}, {"io", "ido", "ido"},
    {"is", "isl", "ice"}, {"it", "ita", "ita"}, {"iu", "iku", "iku"}, {"ja", "jpn", "jpn"}, {"jv", "jav", "jav"},
    {"ka", "kat", "geo"}, {"kg", "kon", "kon"}, {"ki", "kik", "kik"}, {"kj", "kua", "kua"}, {"kk", "kaz", "kaz"},
    {"kl", "kal", "kal"}, {"km", "khm", "khm"}, {"kn", "kan", "kan"}, {"ko", "kor", "kor"}, {"kr", "kau", "kau"},
    {"ks", "kas", "kas"}, {"ku", "kur", "kur"}, {"kv", "kom", "kom"}, {"kw", "cor", "cor"}, {"ky", "kir", "kir"},
    {"la", "lat", "lat"}, {"lb", "ltz", "ltz"}, {"lg", "lug", "lug"}, {"li", "lim", "lim"}, {"ln", "lin", "lin"},
    {"lo", "lao", "lao"}, {"lt", "lit", "lit"}, {"lu", "lub", "lub"}, {"lv", "lav", "lav"}, {"mg", "mlg", "mlg"},
    {"mh", "mah", "mah"}, {"mi", "mri", "mao"}, {"mk", "mkd", "mac"}, {"ml", "mal", "mal"}, {"mn", "mon", "mon"},
    {"mr", "mar", "mar"}, {"ms", "msa", "may"}, {"mt", "mlt", "mlt"}, {"my", "mya", "bur"}, {"na", "nau", "nau"},
    {"nb", "nob", "nob"}, {"nd", "nde", "nde"}, {"ne", "nep", "nep"}, {"ng", "ndo", "ndo"}, {"nl", "nld", "dut"},
    {"nn", "nno", "nno"}, {"no", "nor", "nor"}, {"nr", "nbl", "nbl"}, {"nv", "nav", "nav"}, {"ny", "nya", "nya"},
    {"oc", "oci", "oci"}, {"oj", "oji", "oji"}, {"om", "orm", "orm"}, {"or", "ori", "ori"}, {"os", "oss", "oss"},
    {"pa", "pan", "pan"}, {"pi", "pli", "pli"}, {"pl", "pol", "pol"}, {"ps", "pus", "pus"}, {"pt", "por", "por"},
    {"qu", "que", "que"}, {"rm", "roh", "roh"}, {"rn", "run", "run"}, {"ro", "ron", "rum"}, {"ru", "rus", "rus"},
    {"rw", "kin", "kin"}, {"sa", "san", "san"}, {"sc", "srd", "srd"}, {"sd", "snd", "snd"}, {"se", "sme", "sme"},
    {"sg", "sag", "sag"}, {"si", "sin", "sin"}, {"sk", "slk", "slo"}, {"sl", "slv", "slv"}, {"sm", "smo", "smo"},
    {"sn", "sna", "sna"}, {"so", "som", "som"}, {"sq", "sqi", "alb"}, {"sr", "srp", "srp"}, {"ss", "ssw", "ssw"},
    {"st", "sot", "sot"}, {"su", "sun", "sun"}, {"sv", "swe", "swe"}, {"sw", "swa", "swa"}, {"ta", "tam", "tam"},
    {"te", "tel", "tel"}, {"tg", "tgk", "tgk"}, {"th", "tha", "tha"}, {"ti", "tir", "tir"}, {"tk", "tuk", "tuk"},
    {"tl", "tgl", "tgl"}, {"tn", "tsn", "tsn"}, {"to", "ton", "ton"}, {"tr", "tur", "tur"}, {"ts", "tso", "tso"},
    {"tt", "tat", "tat"}, {"tw", "twi", "twi"}, {"ty", "tah", "tah"}, {"ug", "uig", "uig"}, {"uk", "ukr", "ukr"},
    {"ur", "urd", "urd"}, {"uz", "uzb", "uzb"}, {"ve", "ven", "ven"}, {"vi", "vie", "vie"}, {"vo", "vol", "vol"},
    {"wa", "wln", "wln"}, {"wo", "wol", "wol"}, {"xh", "xho", "xho"}, {"yi", "yid", "yid"}, {"yo", "yor", "yor"},
    {"za", "zha", "zha"}, {"zh", "zho", "chi"}, {"zu", "zul", "zul"},
};

/**
 * code_of() - The code a language tag starts with, in lower case: "pt" of "pt-BR", "eng" of "ENG".
 * @tag:    the tag
 * @length: its bytes
 * @code:   gets the code, CODE_SIZE bytes with its NUL; empty when the tag does not start with a letter
 */
static void code_of(const char *tag, size_t length, char *code)
{
	size_t at = 0;
	for (; at < length && at + 1 < CODE_SIZE && isalpha((unsigned char)tag[at]); at++)
		code[at] = (char)tolower((unsigned char)tag[at]);
	code[at] = 0;
}

/**
 * language_find() - Find a code's language in the table.
 * @code: the code, any of the three, in lower case
 *
 * Return: the language, NULL for a code of none there ("haw", "und").
 */
static const struct language *language_find(const char *code)
{
	for (size_t i = 0; i < sizeof(languages) / sizeof(languages[0]); i++)
		if (strcmp(code, languages[i].two) == 0 || strcmp(code, languages[i].terminologic) == 0 ||
		    strcmp(code, languages[i].bibliographic) == 0)
			return &languages[i];
	return NULL;
}

/**
 * language_same() - Whether two codes stand for the same language: "ger", "deu" and "de" do.
 * @one:     a code, in lower case
 * @another: the other
 *
 * Return: 1 when they do.  Never for a track without a language: an empty code, or "und" (undetermined).
 */
static int language_same(const char *one, const char *another)
{
	if (one[0] == 0 || strcmp(one, "und") == 0)
		return 0;
	const struct language *language = language_find(one);
	return language != NULL ? language == language_find(another) : strcmp(one, another) == 0;
}

/**
 * is_separator() - Whether a character stands between the languages of a list.
 * @character: the character
 *
 * Return: 1 for a comma, a semicolon and a blank.
 */
static int is_separator(char character)
{
	return character == ',' || character == ';' || isspace((unsigned char)character);
}

/**
 * language_rank() - Where a track's language is in the list of those the viewer prefers.
 * @language:  the track's language tag ("pol", "en-US"); empty for none
 * @preferred: the languages preferred, the best first ("pol, eng")
 *
 * Return: the language's place in the list, 0 for the best; LANGUAGE_UNRANKED when it is not there.
 */
size_t language_rank(const char *language, const char *preferred)
{
	char code[CODE_SIZE], wanted[CODE_SIZE];
	code_of(language, strlen(language), code);
	for (size_t place = 0;; place++)
	{
		while (is_separator(*preferred))
			preferred++;
		if (*preferred == 0)
			return LANGUAGE_UNRANKED;
		const char *start = preferred;
		while (*preferred != 0 && !is_separator(*preferred))
			preferred++;
		code_of(start, (size_t)(preferred - start), wanted);
		if (language_same(code, wanted))
			return place;
	}
}
