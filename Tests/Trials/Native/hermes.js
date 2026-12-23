// The end of the file given to Hermes: work.js without its "export" words comes first. The shell of Hermes
// only has a clock of whole milliseconds, so that many runs are measured together.
(function () {
  var agents = make(), heights;
  var run = function (name, f, sum) {
    for (var i = 0; i < 60; i++) f();
    var start = Date.now();
    for (i = 0; i < 120; i++) f();
    var ms = (Date.now() - start) / 120;
    print(JSON.stringify({ name: name, ms: +ms.toFixed(3), sum: sum() }));
  };
  run("crowd", function () { crowd(agents, 1 / 60); }, function () { return agents.reduce(function (s, o) { return s + o.x * 3 + o.y * 5 + o.vx + o.vy; }, 0); });
  run("noise", function () { heights = noise(); }, function () { return heights.reduce(function (s, v) { return s + v; }, 0); });
})();
