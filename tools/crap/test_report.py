from types import SimpleNamespace

from report import match_body, metric


def test_metric_unknown_is_not_zero():
    assert metric(5, [], "branch")["crap"] is None
    assert metric(5, [0, 0], "branch")["crap"] == 30
    assert metric(4, [1, 0], "branch")["crap"] == 6


def test_only_unique_complete_source_attribution():
    source = "bool C::run(int x) { return x > 100 && x < 200; }"
    unit = SimpleNamespace(name="C::run", start_line=1, end_line=1)
    assert match_body(source, "C::run", {"a": source}, {"a": [unit]}) == ("a", 1, 1, "C::run")
    assert match_body(source.replace("100", "101"), "C::run", {"a": source}, {"a": [unit]}) is None
    assert match_body(source, "C::fake", {"a": source}, {"a": [unit]}) is None
    assert match_body(source, "C::run", {"a": source, "b": source}, {"a": [unit], "b": [unit]}) is None
