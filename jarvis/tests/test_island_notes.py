import concurrent.futures
import os
from pathlib import Path
import sqlite3
import stat
import tempfile
import unittest
from unittest.mock import patch

from island_notes import note_intent, notes_reply


class NotesTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.directory = Path(self.temp.name)
        self.path = self.directory / "notes.sqlite3"

    def command(self, text, *, mode='danger-full-access', source='text', owner=0):
        intent = note_intent(text)
        self.assertIsNotNone(intent)
        return notes_reply(intent, directory=self.directory, access_mode=mode, source=source, owner_id=owner)

    def test_deliberate_commands_and_original_content(self):
        for statement in ('remember all my chats', 'do not save note: x', 'мои заметкины',
                          'Can you find notes for me?', '"delete note 2"', '', None):
            self.assertIsNone(note_intent(statement))
        self.assertEqual(note_intent('Запиши заметку: C++ и ՔոԴ\nabc  123').value, 'C++ и ՔոԴ\nabc  123')
        self.assertEqual(self.command('Запиши заметку: C++ и ՔոԴ\nabc  123'), 'Сохранил заметку #1.')
        self.assertEqual(self.command('show note #1'), '#1 C++ и ՔոԴ\nabc  123')
        self.assertEqual(self.command('save note: C++ и ՔոԴ\nabc  123'), 'Already saved as note #1.')
        self.assertIn('1024', self.command('save note: ' + 'a' * 1025))
        self.assertIn('1024', self.command('save note: hi\x00there'))
        self.assertIn('160', self.command('find notes: ' + 'a' * 161))
        self.assertEqual(stat.S_IMODE(self.path.stat().st_mode), 0o600)

    def test_read_only_queries_dont_create_files_and_block_writes(self):
        for mode in ('read-only', 'workspace-write', None):
            self.assertEqual(self.command('my notes', mode=mode), 'No matching notes.')
            self.assertEqual(self.command('Find notes: кофе', mode=mode), 'No matching notes.')
            self.assertIn('Full computer access', self.command('Save note: A', mode=mode))
            self.assertIn('Full computer access', self.command('Clear all notes', mode=mode))
            self.assertFalse(self.path.exists())
        self.command('Save note: Кофе')
        content = self.path.read_bytes()
        self.assertIn('Кофе', self.command('Find notes: кофе', mode='read-only'))
        self.assertIn('Full computer access', self.command('Forget note 1', mode='read-only'))
        self.assertEqual(self.path.read_bytes(), content)
        self.assertEqual([p.name for p in self.directory.iterdir()], ['notes.sqlite3'])

    def test_owner_partition_for_every_operation_and_bulk_clear_only_typed(self):
        self.assertIn('unavailable', self.command('Save note: secret', source='telegram'))
        self.assertIn('unavailable', self.command('Save note: secret', source='telegram', owner=True))
        self.assertIn('unavailable', self.command('Save note: secret', source='other', owner=42))
        self.assertFalse(self.path.exists())
        self.assertIn('#1', self.command('Save note: Island', owner=20))
        self.assertIn('#2', self.command('Save note: Public', source='telegram', owner=30))
        self.assertIn('#3', self.command('Save note: Island', owner=0))
        for command in ('Find notes: Island', 'My notes', 'Show note 1', 'Forget note 1'):
            self.assertNotIn('Island', self.command(command, source='telegram', owner=30))
        self.assertEqual(self.command('My notes', owner=20, source='telegram_voice'), '#1 Island')
        self.assertEqual(self.command('My notes', owner=0), '#3 Island')
        for source in ('microphone', 'telegram_voice'):
            self.assertIn('type', self.command('Clear all notes.', source=source, owner=20))
        self.assertEqual(self.command('Clear all notes', source='telegram', owner=30), 'Notes deleted: 1.')
        self.assertEqual(self.command('My notes', owner=30), 'No matching notes.')
        self.assertEqual(self.command('My notes', owner=20), '#1 Island')

    def test_literal_search_fts_ranking_and_punctuation(self):
        self.command('Save note: Кофе кофе утром')
        self.command('Save note: Берём чай кофе вечером')
        self.command('Save note: C++ 100% & foo OR bar')
        self.command('Save note: C# 1000 foo bar')
        self.assertEqual(self.command('Find notes: C++'), '#3 C++ 100% & foo OR bar')
        self.assertEqual(self.command('Find notes: 100%'), '#3 C++ 100% & foo OR bar')
        self.assertEqual(self.command('Find notes: foo OR bar'), '#3 C++ 100% & foo OR bar')
        self.assertEqual(self.command("Find notes: ' OR 1=1 --"), 'No matching notes.')
        self.assertEqual(self.command('Find notes: foo*'), 'No matching notes.')
        self.assertIn('Кофе кофе утром', self.command('Найди заметки: утром КОФЕ'))
        self.assertEqual(len(self.command('Find notes: КОФЕ').splitlines()), 2)
        self.assertEqual(self.command('Найди заметки утром.', source='microphone'), '#1 Кофе кофе утром')

    def test_runtime_without_fts5_still_finds_unicode_and_requires_all_words(self):
        self.command('Save note: Кофе Telegram')
        self.command('Save note: Кофе alone')
        connect = sqlite3.connect
        class NoFTS(sqlite3.Connection):
            def execute(self, sql, parameters=()):
                if sql.startswith('CREATE VIRTUAL TABLE'):
                    raise sqlite3.OperationalError('no such module: fts5')
                return super().execute(sql, parameters)
        with patch('island_notes.sqlite3.connect', side_effect=lambda *a, **kw: connect(*a, factory=NoFTS, **kw)):
            self.assertEqual(self.command('Find notes: telegram кофе', mode='read-only'), '#1 Кофе Telegram')
            self.assertEqual(len(self.command('Find notes: кофе').splitlines()), 2)

    def test_page_limits_id_deletion_and_no_reuse(self):
        for i in range(6):
            self.command(f'Save note: Task {i}')
        self.assertIn('My notes page 2', self.command('my notes'))
        self.assertEqual(self.command('Мои заметки страница 2.'), '#1 Task 0')
        self.assertIn('Give the note number', self.command('delete note 1?'))
        self.assertIn('number', self.command('delete note 9223372036854775808'))
        self.assertIn('type', self.command('clear all notes?'))
        self.assertEqual(self.command('Удали заметку один.', source='microphone'), 'Удалил заметку #1.')
        self.assertEqual(self.command('show note 1'), 'Note #1 was not found.')
        self.assertEqual(self.command('clear all notes'), 'Notes deleted: 5.')
        self.assertEqual(self.command('Save note: new'), 'Saved note #7.')

    def test_full_notebook_never_overwrites_existing_notes_and_retries_are_idempotent(self):
        with patch('island_notes._MAX_NOTES', 2):
            with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
                answers = list(pool.map(self.command, ['Save note: shared'] * 2))
            self.assertCountEqual(answers, ['Saved note #1.', 'Already saved as note #1.'])
            self.command('Save note: second')
            self.assertIn('Notebook full', self.command('Save note: third'))
            self.assertEqual(self.command('my notes').splitlines(), ['#2 second', '#1 shared'])
            self.assertIn('Already saved', self.command('Save note: shared'))

    def test_unsafe_storage_is_refused_without_modifying_external_files(self):
        with tempfile.TemporaryDirectory() as outside:
            external = Path(outside, 'private')
            external.write_bytes(b'untouched')
            for make_link in (lambda: self.path.symlink_to(external), lambda: os.link(external, self.path)):
                make_link()
                self.assertIn('Could not access', self.command('Save note: hello'))
                self.assertIn('Could not access', self.command('Find notes: hello', mode='read-only'))
                self.assertEqual(external.read_bytes(), b'untouched')
                self.path.unlink()
            self.command('Save note: first')
            journal = self.path.with_name(self.path.name + '-journal')
            journal.symlink_to(external)
            self.assertIn('Could not access', self.command('Save note: next'))
            self.assertEqual(external.read_bytes(), b'untouched')
            journal.unlink()
            self.path.chmod(0o644)
            self.assertIn('Could not access', self.command('Find notes: first', mode='read-only'))


if __name__ == '__main__':
    unittest.main()
