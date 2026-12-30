"""发布回执不能继承旧包的 UI 结果，也不能把零项或跳过算作通过。"""
import sys,unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'scripts'))
from candidate_checks import checked_counts, release_status, ui_result, UI_CASES

class CandidateTests(unittest.TestCase):
    def test_summary_must_belong_to_one_run(self):
        """通过的旧日志不能掩盖后续失败、重复计数或未执行的批次。"""
        for name, summary, failure in (
            ('python', 'Ran 2 tests in 0.1s\n\nOK', 'Ran 1 test in 0.1s\nFAILED'),
            ('extension', '# tests 2\n# pass 2\n# fail 0\n# skipped 0\n# todo 0\n# cancelled 0', '# fail 1'),
            ('PBsyncCoreTests', "Test Suite 'All tests' passed\n Executed 2 tests, with 0 failures", "Test Suite 'All tests' failed"),
        ):
            with self.subTest(name=name):
                self.assertEqual(checked_counts(name, summary.replace('\n', '\r\n')), 2)
                with self.assertRaises(ValueError):
                    checked_counts(name, summary + '\n' + failure)
        self.assertEqual(release_status([], {}, None)['automated'], '失败')

    def test_zero_and_skipped(self):
        for text in ('Ran 0 tests in 0.0s\nOK','Ran 2 tests in 0.1s\nOK (skipped=1)'):
            with self.assertRaises(ValueError): checked_counts('python',text)

    def test_receipt_requires_same_app_and_extension(self):
        current = {p:[{'cdhash':'a'},{'cdhash':'b'}] for p in UI_CASES}
        receipt = {p:{'cdhashes':['a','b'],'observations':{k:{'status':'通过','observed':'测试观察'} for k in cases}} for p,cases in UI_CASES.items()}
        self.assertEqual(ui_result(receipt,current),'通过')
        # 空白或布尔标记无法说明这次构建实际观察到的结果。
        for invalid in ('   ', True):
            receipt['mac']['observations']['unlock']['observed'] = invalid
            self.assertNotEqual(ui_result(receipt,current),'通过')
        receipt['mac']['observations']['unlock']['observed'] = '测试观察'
        receipt['mac']['cdhashes'][1]='different'
        self.assertNotEqual(ui_result(receipt,current),'通过')
        self.assertNotEqual(ui_result(None,current),'通过')
