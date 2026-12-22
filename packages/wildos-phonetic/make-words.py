#!/usr/bin/python3
"""Writes the word file a person starts typing Hindi or Marathi with.

    make-words.py words/hi.txt OUT

It is a Varnam learnings file (Varnam has no shared dictionary): the words
with how common each is, and how people spell some of them in English
letters. learned_on stays 0 for every word here, which is how the person's
own words are told apart, ranked first and cleared.
"""

import sqlite3
import sys

source, out = sys.argv[1:3]
db = sqlite3.connect(out)
# Varnam 1.9.0's own tables (govarnam/migrations). The longer prefix indexes
# keep the first letters of a word quick with this many words.
db.executescript("""
    create table metadata (key text unique, value text);
    create table words (id integer primary key, word text unique, weight integer default 1, learned_on integer);
    create table patterns (pattern text not null collate nocase, word_id integer not null,
        foreign key (word_id) references words (id) on delete cascade, primary key (pattern, word_id));
    create virtual table words_fts using fts5(word, weight unindexed, learned_on unindexed,
        content='words', content_rowid='id', tokenize='ascii', prefix='1 2 3 4');
    create trigger words_ai after insert on words begin
        insert into words_fts (rowid, word) values (new.id, new.word);
    end;
    create trigger words_ad after delete on words begin
        insert into words_fts (words_fts, rowid, word) values ('delete', old.id, old.word);
    end;
    create trigger words_au after update on words begin
        insert into words_fts (words_fts, rowid, word) values ('delete', old.id, old.word);
        insert into words_fts (rowid, word) values (new.id, new.word);
    end;
""")
with open(source, encoding="utf-8") as lines:
    number = 0
    for line in lines:
        if line.startswith("#"):
            continue
        number += 1
        word, weight, *spellings = line.split()
        db.execute("insert into words values (?, ?, ?, 0)", (number, word, int(weight)))
        db.executemany("insert or ignore into patterns values (?, ?)", [(s, number) for s in spellings])
db.commit()
db.execute("insert into words_fts (words_fts) values ('optimize')")
db.commit()
db.execute("vacuum")
