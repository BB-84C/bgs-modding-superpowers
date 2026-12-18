"""A LAND's file-local texture has to follow two independent xEdit locators."""
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import terrain_pages as pages  # noqa: E402


class TerrainPageLinks(unittest.TestCase):
    def test_two_land_files_reuse_the_same_local_number(self):
        def cell(canonical):
            return {'layers': [{'texture': {'formId': '03000F5C', 'canonicalFormId': canonical}}]}

        document = {'cells': [cell('FE00AF5C'), cell('FE012F5C')], 'grass': {'ltex': {
            'FE00AF5C': {'sourceFile': 'Shore.esp', 'status': 'resolved'},
            'FE012F5C': {'sourceFile': 'Rock.esp', 'status': 'resolved'},
        }}}
        calls = []

        def caller(pipe, command, args, label):
            calls.append((command, args.get('file'), args.get('formId')))
            if command == 'files.list':
                return {'files': [{'fileName': 'Skyrim.esm', 'loadOrderFileId': '00'},
                                  {'fileName': 'Patch.esl', 'loadOrderFileId': 'FE 02C'}]}
            if command == 'records.winning_override':
                owner = {'0001301E': 'Skyrim.esm', 'FE02C123': 'Patch.esl'}[args['formId']]
                self.assertEqual(args['file'], owner)
                return {'object': {'signature': 'TXST'}, 'locator': {
                    'file': 'StoneFix.esp' if owner == 'Patch.esl' else owner, 'formId': args['formId']}}
            self.assertEqual(command, 'elements.children')
            fields = {('Shore.esp', 'FE00AF5C'): ('TNAM', 'River [TXST:0001301E]'),
                      ('Rock.esp', 'FE012F5C'): ('TNAM', 'Stone [TXST:FE02C123]'),
                      ('Skyrim.esm', '0001301E'): ('TX00', r'Landscape\RiverbedEdge.dds'),
                      ('StoneFix.esp', 'FE02C123'): ('TX00', r'Landscape\Stone.dds')}
            name, value = fields[(args['file'], args['formId'])]
            return {'children': [{'object': {'name': name, 'value': value}}]}

        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / 'stub.dds'
            path.write_bytes(b'fixture')
            pages.canonicalize_land_textures(document)
            self.assertEqual(pages.collect_ltex_ids(document), ['FE00AF5C', 'FE012F5C'])
            table = pages.resolve_pages(caller=caller, pipe=None, file_name='Skyrim.esm',
                                         document=document, extract=lambda key: str(path), assets_root=temp)
        self.assertEqual(table['pages']['FE00AF5C']['logical'], 'textures/landscape/riverbededge.dds')
        self.assertEqual(table['pages']['FE012F5C']['logical'], 'textures/landscape/stone.dds')
        self.assertEqual(sum(command == 'files.list' for command, _, _ in calls), 1)

    def test_missing_links_do_not_select_same_number_in_master(self):
        document = {'cells': [{'layers': [
            {'texture': {'formId': '01000005', 'canonicalFormId': None}},
            {'texture': {'formId': '00000005', 'canonicalFormId': 'FE001005'}}]}],
            'grass': {'ltex': {'FE001005': {'sourceFile': 'Removed.esp', 'status': 'deleted'}}}}
        pages.canonicalize_land_textures(document)
        def unexpected(*args):
            self.fail(f'should not access unlinked or deleted page: {args}')
        table = pages.resolve_pages(caller=unexpected, pipe=None, file_name='Skyrim.esm',
                                    document=document, extract=unexpected, assets_root=None)
        self.assertNotIn('01000005', table['pages'])
        self.assertNotEqual(table['pages']['FE001005']['status'], 'resolved')

    def test_legacy_record_not_found_still_degrades_and_transport_errors_escape(self):
        doc = {'cells': [{'layers': [{'texture': {'formId': '00000005'}}]}]}
        pages.canonicalize_land_textures(doc)
        def fail(*args):
            raise RuntimeError(reason)
        def resolve():
            return pages.resolve_pages(caller=fail, pipe=None, file_name='Skyrim.esm',
                                       document=doc, extract=None, assets_root=None)
        reason = 'record_not_found'
        self.assertEqual(resolve()['pages']['00000005']['status'], 'no texture declared')
        reason = 'transport timeout'
        with self.assertRaisesRegex(RuntimeError, reason):
            resolve()


if __name__ == '__main__':
    unittest.main()
