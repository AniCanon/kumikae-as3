const assert = require("node:assert/strict");
const test = require("node:test");
const grammar = require("../syntaxes/actionscript.tmLanguage.json");

function scope(line, word) {
  const start = line.indexOf(word);
  for (const rule of grammar.patterns) {
    if (!rule.match) continue;
    const match = [...line.matchAll(new RegExp(rule.match, "g"))].find(item => item.index === start);
    if (match) return rule.name;
  }
}

test("concurrency syntax has distinct modifier, control flow and built-in type scopes", () => {
  assert.equal(scope("public async function waves()", "async"), "storage.modifier.actionscript");
  for (const line of ["for each await (", "var tile = await job;", "yield tile;"]) {
    const word = line.includes("await") ? "await" : "yield";
    assert.equal(scope(line, word), "keyword.control.actionscript");
  }
  for (const name of ["Task", "Stream", "Sequence", "Cancelled", "Worker", "AtomicInt", "Parallel"]) {
    assert.equal(scope("var value:" + name, name), "support.type.actionscript");
  }
  assert.notEqual(scope("var await:int", "await"), "keyword.control.actionscript");
  assert.notEqual(scope("owner.yield()", "yield"), "keyword.control.actionscript");
  assert.notEqual(scope("public var async:int", "async"), "storage.modifier.actionscript");
});
