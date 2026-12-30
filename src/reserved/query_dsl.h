/*
 * Copyright © 2026 Germán Méndez Bravo (Kronuz)
 * Copyright (c) 2015-2019 Dubalu LLC
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

#pragma once

#include "reserved/reserved.h"

constexpr const char RESERVED_QUERYDSL_FROM[]               = RESERVED__ "from";
constexpr const char RESERVED_QUERYDSL_IN[]                 = RESERVED__ "in";
constexpr const char RESERVED_QUERYDSL_QUERY[]              = RESERVED__ "query";
constexpr const char RESERVED_QUERYDSL_RANGE[]              = RESERVED__ "range";
constexpr const char RESERVED_QUERYDSL_TO[]                 = RESERVED__ "to";
constexpr const char RESERVED_QUERYDSL_LIMIT[]              = RESERVED__ "limit";
constexpr const char RESERVED_QUERYDSL_CHECK_AT_LEAST[]     = RESERVED__ "check_at_least";
constexpr const char RESERVED_QUERYDSL_OFFSET[]             = RESERVED__ "offset";
constexpr const char RESERVED_QUERYDSL_SORT[]               = RESERVED__ "sort";
constexpr const char RESERVED_QUERYDSL_SELECTOR[]           = RESERVED__ "selector";
constexpr const char RESERVED_QUERYDSL_ORDER[]              = RESERVED__ "order";
constexpr const char RESERVED_QUERYDSL_METRIC[]             = RESERVED__ "metric";
constexpr const char RESERVED_QUERYDSL_ICASE[]              = RESERVED__ "icase";
constexpr const char RESERVED_QUERYDSL_BOOST[]              = RESERVED__ "boost";
constexpr const char RESERVED_QUERYDSL_PARTIAL[]            = RESERVED__ "partial";
constexpr const char RESERVED_QUERYDSL_FUZZY[]              = RESERVED__ "fuzzy";

constexpr const char RESERVED_QUERYDSL_AND[]                = RESERVED__ "and";
constexpr const char RESERVED_QUERYDSL_OR[]                 = RESERVED__ "or";
constexpr const char RESERVED_QUERYDSL_NOT[]                = RESERVED__ "not";
constexpr const char RESERVED_QUERYDSL_AND_NOT[]            = RESERVED__ "and_not";
constexpr const char RESERVED_QUERYDSL_XOR[]                = RESERVED__ "xor";
constexpr const char RESERVED_QUERYDSL_AND_MAYBE[]          = RESERVED__ "and_maybe";
constexpr const char RESERVED_QUERYDSL_FILTER[]             = RESERVED__ "filter";
constexpr const char RESERVED_QUERYDSL_NEAR[]               = RESERVED__ "near";
constexpr const char RESERVED_QUERYDSL_PHRASE[]             = RESERVED__ "phrase";
constexpr const char RESERVED_QUERYDSL_SCALE_WEIGHT[]       = RESERVED__ "scale_weight";
constexpr const char RESERVED_QUERYDSL_SYNONYM[]            = RESERVED__ "synonym";
constexpr const char RESERVED_QUERYDSL_MAX[]                = RESERVED__ "max";
constexpr const char RESERVED_QUERYDSL_WILDCARD[]           = RESERVED__ "wildcard";
constexpr const char RESERVED_QUERYDSL_EDIT_DISTANCE[]      = RESERVED__ "edit_distance";

constexpr const char RESERVED_QUERYDSL_MATCH_ALL[]          = RESERVED__ "match_all";
constexpr const char RESERVED_QUERYDSL_MATCH_NONE[]         = RESERVED__ "match_none";

// Elasticsearch's more_like_this and its parameters (src/more_like_this.h).
constexpr const char RESERVED_QUERYDSL_MORE_LIKE_THIS[]     = RESERVED__ "more_like_this";
constexpr const char RESERVED_QUERYDSL_LIKE[]               = RESERVED__ "like";
constexpr const char RESERVED_QUERYDSL_UNLIKE[]             = RESERVED__ "unlike";
constexpr const char RESERVED_QUERYDSL_FIELDS[]             = RESERVED__ "fields";
constexpr const char RESERVED_QUERYDSL_MAX_QUERY_TERMS[]    = RESERVED__ "max_query_terms";
constexpr const char RESERVED_QUERYDSL_MIN_TERM_FREQ[]      = RESERVED__ "min_term_freq";
constexpr const char RESERVED_QUERYDSL_MIN_DOC_FREQ[]       = RESERVED__ "min_doc_freq";
constexpr const char RESERVED_QUERYDSL_MAX_DOC_FREQ[]       = RESERVED__ "max_doc_freq";
constexpr const char RESERVED_QUERYDSL_MIN_WORD_LENGTH[]    = RESERVED__ "min_word_length";
constexpr const char RESERVED_QUERYDSL_MAX_WORD_LENGTH[]    = RESERVED__ "max_word_length";
constexpr const char RESERVED_QUERYDSL_MINIMUM_SHOULD_MATCH[] = RESERVED__ "minimum_should_match";
constexpr const char RESERVED_QUERYDSL_INCLUDE[]            = RESERVED__ "include";
