"""模拟选区读取器，验证长文回读的页边界和出错时的释放顺序。"""
import runpy
import unittest
from pathlib import Path
from unittest.mock import MagicMock, patch

checks = runpy.run_path(str(Path(__file__).resolve().parents[1] / 'scripts/check-bookmark-web-pdf.py'))
FIRST = '海上日记 中文正文 def tide(): 日月山水 ⽇⽉⼭⽔ 𠮷野 跨样式 保留 原文'
BODY = 'Offline page content.\n' * 85
LAST = '最后一行 END'


class PdfReadbackTests(unittest.TestCase):
    def verify(self, pages, count=3):
        reader = MagicMock()
        document = reader.PdfDocument.return_value.__enter__.return_value
        document.__len__.return_value = len(pages)
        def open_page(index):
            page = MagicMock()
            page.get_textpage.return_value.get_text_bounded.return_value = pages[index]
            self.addCleanup(page.close.assert_called_once)
            self.addCleanup(page.get_textpage.return_value.close.assert_called_once)
            return page
        document.__getitem__.side_effect = open_page
        with patch.dict('sys.modules', pypdfium2=reader):
            checks['check_text'](Path('fixture.pdf'), count)
        return document

    def test_readable_pages_match_rendering(self):
        self.assertEqual(self.verify([FIRST, BODY, LAST]).__getitem__.call_count, 3)
        for pages in ([], [FIRST, BODY + LAST]):
            with self.assertRaisesRegex(ValueError, '页数'):
                self.verify(pages)

    def test_missing_first_page_is_not_relabelled(self):
        # 即使渲染器报告成功，遗漏第一页也不能重新编号后继续验收。
        def render(args, check):
            for number in ('02', '03'):
                Path(args[-1] + '-' + number + '.png').touch()
        with patch.dict('sys.modules', PIL=MagicMock()), patch('subprocess.run', side_effect=render):
            with self.assertRaisesRegex(ValueError, '不连续'):
                checks['check'](Path('fixture.pdf'))

    def test_rejects_hidden_missing_and_duplicate_text(self):
        for pages in ([FIRST, ' ', LAST], [FIRST, BODY + LAST, LAST], [FIRST, BODY, LAST * 2],
                      [FIRST, BODY + '隐藏选区标记', LAST], [FIRST, BODY + FIRST, LAST],
                      [FIRST, BODY, '末页'], [FIRST, '缺少正文', LAST]):
            with self.subTest(pages=pages), self.assertRaises(ValueError):
                self.verify(pages)
