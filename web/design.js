(function (global) {
  "use strict";

  var data = global.OISC_DESIGN_DATA;
  if (!data) {
    document.body.textContent = "design-data.js failed to load";
    throw new Error("OISC_DESIGN_DATA is unavailable");
  }

  var REQUIRED_WORKLOAD_FIELDS = [
    "model",
    "steps",
    "lanes",
    "code_bytes",
    "word_reads",
    "word_writes",
    "pc_redirects",
    "control_ops",
    "lane_slots",
    "data_lane_ops"
  ];
  var RESOURCE_KEYS = ["issue", "fetch", "read", "write", "redirects", "patches", "control"];
  var CONTROL_IDS = {
    frequency_hz: ["frequencyRange", "frequencyNumber"],
    issue_width: ["issueRange", "issueNumber"],
    fetch_bytes_per_cycle: ["fetchRange", "fetchNumber"],
    read_ports: ["readRange", "readNumber"],
    write_ports: ["writeRange", "writeNumber"],
    redirect_penalty_cycles: ["redirectRange", "redirectNumber"],
    patch_penalty_cycles: ["patchRange", "patchNumber"],
    control_penalty_cycles: ["controlRange", "controlNumber"],
    sram_bytes: ["sramRange", "sramNumber"],
    dram_bandwidth_Bps: ["dramRange", "dramNumber"],
    lane_utilization_threshold: ["laneRange", "laneNumber"]
  };
  var BOTTLENECK_LABELS = {
    SRAM: "SRAM CAPACITY",
    bandwidth: "DRAM BANDWIDTH",
    redirects: "REDIRECT PENALTY",
    patches: "PATCH PENALTY",
    control: "CONTROL PENALTY",
    ports: "MEMORY PORTS",
    "lane-underutilization": "SIMD LANES",
    balanced: "BALANCED"
  };

  var integerFormatter = new Intl.NumberFormat("en-US", {
    maximumFractionDigits: 0
  });
  var decimalFormatter = new Intl.NumberFormat("en-US", {
    maximumFractionDigits: 2
  });
  var state = {
    workloadIndex: 0,
    config: clone(data.configs[1] || data.configs[0]),
    activePresetName: null,
    projection: null
  };
  var refs = {};

  function clone(value) {
    return JSON.parse(JSON.stringify(value));
  }

  function finiteNumber(value, label) {
    if (typeof value !== "number" || !Number.isFinite(value)) {
      throw new TypeError(label + " must be a finite number");
    }
    return value;
  }

  function positiveNumber(value, label, integer) {
    finiteNumber(value, label);
    if (value <= 0) {
      throw new RangeError(label + " must be > 0");
    }
    if (integer && !Number.isInteger(value)) {
      throw new RangeError(label + " must be an integer");
    }
    return value;
  }

  function nonNegativeNumber(value, label) {
    finiteNumber(value, label);
    if (value < 0) {
      throw new RangeError(label + " must be >= 0");
    }
    return value;
  }

  function ceilDiv(numerator, denominator) {
    return Math.floor((numerator + denominator - 1) / denominator);
  }

  function ceilRatio(numerator, denominator) {
    return Math.ceil(numerator / denominator);
  }

  function clamp(value, minimum, maximum) {
    return Math.min(Math.max(value, minimum), maximum);
  }

  function formatInteger(value) {
    return integerFormatter.format(Math.round(value));
  }

  function formatCompact(value) {
    if (Math.abs(value) >= 1e9) {
      return decimalFormatter.format(value / 1e9) + "G";
    }
    if (Math.abs(value) >= 1e6) {
      return decimalFormatter.format(value / 1e6) + "M";
    }
    if (Math.abs(value) >= 1e3) {
      return decimalFormatter.format(value / 1e3) + "k";
    }
    return decimalFormatter.format(value);
  }

  function formatTime(seconds) {
    if (seconds >= 1) {
      return decimalFormatter.format(seconds) + " s";
    }
    if (seconds >= 1e-3) {
      return decimalFormatter.format(seconds * 1e3) + " ms";
    }
    if (seconds >= 1e-6) {
      return decimalFormatter.format(seconds * 1e6) + " us";
    }
    return decimalFormatter.format(seconds * 1e9) + " ns";
  }

  function formatBytes(bytes) {
    if (bytes >= 1024 * 1024 * 1024) {
      return decimalFormatter.format(bytes / (1024 * 1024 * 1024)) + " GiB";
    }
    if (bytes >= 1024 * 1024) {
      return decimalFormatter.format(bytes / (1024 * 1024)) + " MiB";
    }
    if (bytes >= 1024) {
      return decimalFormatter.format(bytes / 1024) + " KiB";
    }
    return formatInteger(bytes) + " B";
  }

  function formatBandwidth(bytesPerSecond) {
    if (bytesPerSecond >= 1e9) {
      return decimalFormatter.format(bytesPerSecond / 1e9) + " GB/s";
    }
    if (bytesPerSecond >= 1e6) {
      return decimalFormatter.format(bytesPerSecond / 1e6) + " MB/s";
    }
    if (bytesPerSecond >= 1e3) {
      return decimalFormatter.format(bytesPerSecond / 1e3) + " kB/s";
    }
    return decimalFormatter.format(bytesPerSecond) + " B/s";
  }

  function formatPercent(fraction) {
    return decimalFormatter.format(fraction * 100) + "%";
  }

  function normalizeWorkload(workload) {
    if (!workload || typeof workload !== "object") {
      throw new TypeError("workload must be an object");
    }
    var normalized = Object.assign({}, workload);
    REQUIRED_WORKLOAD_FIELDS.forEach(function (key) {
      normalized[key] = finiteNumber(workload[key], "workload." + key);
      if (normalized[key] < 0) {
        throw new RangeError("workload." + key + " must be >= 0");
      }
    });
    if (normalized.lanes <= 0) {
      throw new RangeError("workload.lanes must be > 0");
    }
    return normalized;
  }

  function normalizeConfig(raw) {
    if (!raw || typeof raw !== "object") {
      throw new TypeError("config must be an object");
    }
    var config = Object.assign({}, raw);
    ["frequency_hz", "fetch_bytes_per_cycle", "dram_bandwidth_Bps"].forEach(function (key) {
      positiveNumber(config[key], "config." + key, false);
    });
    ["issue_width", "read_ports", "write_ports", "sram_bytes"].forEach(function (key) {
      positiveNumber(config[key], "config." + key, true);
    });
    ["redirect_penalty_cycles", "patch_penalty_cycles", "control_penalty_cycles"].forEach(function (key) {
      nonNegativeNumber(config[key], "config." + key);
    });
    config.instruction_bytes = positiveNumber(
      config.instruction_bytes === undefined ? 12 : config.instruction_bytes,
      "config.instruction_bytes",
      true
    );
    config.word_bytes = positiveNumber(
      config.word_bytes === undefined ? 4 : config.word_bytes,
      "config.word_bytes",
      true
    );
    config.lane_utilization_threshold = finiteNumber(
      config.lane_utilization_threshold === undefined ? 0.75 : config.lane_utilization_threshold,
      "config.lane_utilization_threshold"
    );
    if (config.lane_utilization_threshold <= 0 || config.lane_utilization_threshold > 1) {
      throw new RangeError("config.lane_utilization_threshold must be in (0, 1]");
    }
    config.penalty_share_threshold = finiteNumber(
      config.penalty_share_threshold === undefined ? 0.2 : config.penalty_share_threshold,
      "config.penalty_share_threshold"
    );
    if (config.penalty_share_threshold <= 0 || config.penalty_share_threshold > 1) {
      throw new RangeError("config.penalty_share_threshold must be in (0, 1]");
    }
    config.name = typeof config.name === "string" && config.name ? config.name : "custom";
    return config;
  }

  function diagnostic(kind, severity, score, priority, detail, metrics) {
    return {
      kind: kind,
      severity: severity,
      score: score,
      priority: priority,
      detail: detail,
      metrics: metrics
    };
  }

  function diagnose(workload, config, projected) {
    var diagnostics = [];
    var sramRequired = projected.sramRequiredBytes;
    var sramAvailable = config.sram_bytes;
    if (sramRequired > sramAvailable) {
      var sramRatio = sramRequired / sramAvailable;
      diagnostics.push(diagnostic(
        "SRAM",
        "critical",
        sramRatio,
        3,
        formatBytes(sramRequired) + " of code exceeds the " + formatBytes(sramAvailable) + " SRAM capacity.",
        {
          requiredBytes: sramRequired,
          availableBytes: sramAvailable,
          pressure: sramRatio
        }
      ));
    }

    if (projected.bandwidthReq > config.dram_bandwidth_Bps) {
      var bandwidthRatio = projected.bandwidthReq / config.dram_bandwidth_Bps;
      diagnostics.push(diagnostic(
        "bandwidth",
        "critical",
        bandwidthRatio,
        3,
        "Logical traffic needs " + formatBandwidth(projected.bandwidthReq) +
          " against a " + formatBandwidth(config.dram_bandwidth_Bps) + " limit.",
        {
          requiredBps: projected.bandwidthReq,
          availableBps: config.dram_bandwidth_Bps,
          pressure: bandwidthRatio
        }
      ));
    }

    var cycles = Math.max(projected.cyclesProxy, 1);
    var threshold = config.penalty_share_threshold;
    var penaltySpecs = [
      ["redirects", projected.redirectPenaltyCycles, workload.pc_redirects, config.redirect_penalty_cycles, "PC redirects"],
      ["patches", projected.patchPenaltyCycles, workload.code_writes, config.patch_penalty_cycles, "self-modifying code patches"],
      ["control", projected.controlPenaltyCycles, workload.control_ops, config.control_penalty_cycles, "control operations"]
    ];
    penaltySpecs.forEach(function (spec) {
      var kind = spec[0];
      var penaltyCycles = spec[1];
      var count = spec[2];
      var unitCycles = spec[3];
      var label = spec[4];
      var share = penaltyCycles / cycles;
      if (penaltyCycles > 0 && share >= threshold) {
        diagnostics.push(diagnostic(
          kind,
          "warning",
          share / threshold,
          2,
          label + " add " + formatInteger(penaltyCycles) + " cycles (" +
            formatPercent(share) + " of the projected budget).",
          {
            count: count,
            cyclesPerEvent: unitCycles,
            penaltyCycles: penaltyCycles,
            shareOfCycles: share,
            threshold: threshold
          }
        ));
      }
    });

    var portCycles = Math.max(projected.readPortCycles, projected.writePortCycles);
    var issueFetchFloor = Math.max(projected.issueCycles, projected.fetchCycles, 1);
    if (portCycles >= issueFetchFloor) {
      var portPressure = portCycles / issueFetchFloor;
      diagnostics.push(diagnostic(
        "ports",
        portPressure === 1 ? "binding" : "warning",
        portPressure,
        1,
        "Memory ports need " + formatInteger(portCycles) + " cycles versus an " +
          formatInteger(issueFetchFloor) + "-cycle issue/fetch floor.",
        {
          readPortCycles: projected.readPortCycles,
          writePortCycles: projected.writePortCycles,
          issueFetchFloorCycles: issueFetchFloor,
          pressure: portPressure
        }
      ));
    }

    var laneThreshold = config.lane_utilization_threshold;
    if (workload.model === 4 && workload.lanes > 1 && projected.utilization < laneThreshold) {
      diagnostics.push(diagnostic(
        "lane-underutilization",
        "warning",
        (laneThreshold - projected.utilization) / laneThreshold,
        2,
        "SIMD active-lane fraction is " + formatPercent(projected.utilization) +
          ", below the configured " + formatPercent(laneThreshold) + " threshold.",
        {
          utilization: projected.utilization,
          threshold: laneThreshold,
          laneSlots: workload.lane_slots,
          activeDataLanes: workload.data_lane_ops
        }
      ));
    }
    return diagnostics;
  }

  function primaryDiagnostic(diagnostics) {
    if (!diagnostics.length) {
      return null;
    }
    return diagnostics.slice().sort(function (left, right) {
      if (left.priority !== right.priority) {
        return right.priority - left.priority;
      }
      if (left.score !== right.score) {
        return right.score - left.score;
      }
      if (left.kind === right.kind) {
        return 0;
      }
      return left.kind < right.kind ? 1 : -1;
    })[0];
  }

  function project(workloadInput, configInput) {
    var workload = normalizeWorkload(workloadInput);
    var config = normalizeConfig(configInput);
    var instructionBytes = config.instruction_bytes;
    var wordBytes = config.word_bytes;
    var issueCycles = ceilDiv(workload.steps, config.issue_width);
    var instructionFetchBytes = workload.steps * instructionBytes;
    var fetchCycles = ceilRatio(instructionFetchBytes, config.fetch_bytes_per_cycle);
    var readPortCycles = ceilDiv(workload.word_reads, config.read_ports);
    var writePortCycles = ceilDiv(workload.word_writes, config.write_ports);
    var baseCycles = Math.max(issueCycles, fetchCycles, readPortCycles, writePortCycles);
    var redirectPenaltyCycles = Math.trunc(workload.pc_redirects * config.redirect_penalty_cycles);
    var patchPenaltyCycles = Math.trunc(workload.code_writes * config.patch_penalty_cycles);
    var controlPenaltyCycles = Math.trunc(workload.control_ops * config.control_penalty_cycles);
    var cyclesProxy = baseCycles + redirectPenaltyCycles + patchPenaltyCycles + controlPenaltyCycles;
    var dataReadBytes = workload.word_reads * wordBytes;
    var dataWriteBytes = workload.word_writes * wordBytes;
    var logicalBytes = instructionFetchBytes + dataReadBytes + dataWriteBytes;
    var timeAtFreq = cyclesProxy ? cyclesProxy / config.frequency_hz : 0;
    var bandwidthReq = timeAtFreq ? logicalBytes / timeAtFreq : 0;
    var sramRequiredBytes = workload.code_bytes;
    var utilization;
    var totalUtilization;
    if (workload.model === 4) {
      utilization = workload.lane_slots ? workload.data_lane_ops / workload.lane_slots : 0;
      utilization = clamp(utilization, 0, 1);
      var totalSlots = workload.steps * workload.lanes;
      totalUtilization = totalSlots ? workload.data_lane_ops / totalSlots : 0;
      totalUtilization = clamp(totalUtilization, 0, 1);
    } else {
      utilization = workload.steps ? 1 : 0;
      totalUtilization = utilization;
    }

    var projected = {
      issueCycles: issueCycles,
      instructionFetchBytes: instructionFetchBytes,
      fetchCycles: fetchCycles,
      readPortCycles: readPortCycles,
      writePortCycles: writePortCycles,
      baseCycles: baseCycles,
      redirectPenaltyCycles: redirectPenaltyCycles,
      patchPenaltyCycles: patchPenaltyCycles,
      controlPenaltyCycles: controlPenaltyCycles,
      cyclesProxy: cyclesProxy,
      dataReadBytes: dataReadBytes,
      dataWriteBytes: dataWriteBytes,
      logicalBytes: logicalBytes,
      timeAtFreq: timeAtFreq,
      bandwidthReq: bandwidthReq,
      sramRequiredBytes: sramRequiredBytes,
      sramFit: sramRequiredBytes <= config.sram_bytes,
      utilization: utilization,
      totalUtilization: totalUtilization
    };
    projected.diagnostics = diagnose(workload, config, projected);
    var primary = primaryDiagnostic(projected.diagnostics);
    projected.bottleneck = primary ? primary.kind : "balanced";
    projected.primaryDiagnostic = primary;
    return projected;
  }

  function findPreset() {
    var keys = Object.keys(CONTROL_IDS);
    for (var index = 0; index < data.configs.length; index += 1) {
      var preset = data.configs[index];
      var matches = keys.every(function (key) {
        return Number(state.config[key]) === Number(preset[key]);
      });
      if (matches) {
        return preset.name;
      }
    }
    return null;
  }

  function currentWorkload() {
    return data.workloads[state.workloadIndex];
  }

  function byId(id) {
    return document.getElementById(id);
  }

  function cacheRefs() {
    [
      "profileCount", "testState", "testStateValue", "selfTestButton",
      "workloadSelect", "workloadModel", "presetButtons", "profileKind",
      "measuredSteps", "measuredMemory", "measuredRedirects", "measuredCode",
      "measuredLanes", "measuredControl", "activePreset", "cyclesValue",
      "cyclesDetail", "timeValue", "timeDetail", "bandwidthValue",
      "bandwidthDetail", "sramValue", "sramDetail", "bottleneckValue",
      "bottleneckDetail", "laneValue", "laneDetail", "projectionEquation",
      "totalCycles", "baseShare", "compositionBar", "compositionBase",
      "compositionRedirect", "compositionPatch", "compositionControl",
      "legendBase", "legendRedirect", "legendPatch", "legendControl",
      "resourceRows", "diagnosticCount", "diagnosticList", "comparisonBody",
      "instructionBytes", "wordBytes", "penaltyThreshold", "diagnosticResult"
    ].forEach(function (id) {
      refs[id] = byId(id);
    });
  }

  function initPresetButtons() {
    data.configs.forEach(function (config) {
      var button = document.createElement("button");
      button.type = "button";
      button.className = "preset-button";
      button.dataset.preset = config.name;
      var label = document.createElement("span");
      label.textContent = config.name.replace(/_/g, " ");
      var detail = document.createElement("small");
      detail.textContent = decimalFormatter.format(config.frequency_hz / 1e9) +
        " GHz / " + config.issue_width + "-wide / " +
        formatBytes(config.sram_bytes);
      button.appendChild(label);
      button.appendChild(detail);
      button.addEventListener("click", function () {
        applyPreset(config.name);
      });
      refs.presetButtons.appendChild(button);
    });
  }

  function initWorkloadSelect() {
    data.workloads.forEach(function (workload, index) {
      var option = document.createElement("option");
      option.value = String(index);
      option.textContent = workload.case + "  /  M" + workload.model +
        (workload.lanes > 1 ? " / " + workload.lanes + " lanes" : "");
      refs.workloadSelect.appendChild(option);
    });
    refs.workloadSelect.value = String(state.workloadIndex);
    refs.profileCount.textContent = data.workloads.length + " WORKLOADS";
    refs.workloadSelect.addEventListener("change", function () {
      state.workloadIndex = Number(refs.workloadSelect.value);
      render();
    });
  }

  function rowForKey(key) {
    var ids = CONTROL_IDS[key];
    var number = byId(ids[1]);
    return number.closest(".control-row");
  }

  function displayValueFor(row, config) {
    var scale = Number(row.dataset.scale || 1);
    var decimals = Number(row.dataset.decimals || 0);
    return (Number(config[row.dataset.key]) / scale).toFixed(decimals);
  }

  function writeControlValues(config) {
    Object.keys(CONTROL_IDS).forEach(function (key) {
      var row = rowForKey(key);
      var ids = CONTROL_IDS[key];
      var value = displayValueFor(row, config);
      var range = byId(ids[0]);
      var number = byId(ids[1]);
      range.value = value;
      number.value = value;
      range.setAttribute("aria-invalid", "false");
      number.setAttribute("aria-invalid", "false");
      row.dataset.invalid = "false";
    });
    refs.instructionBytes.textContent = state.config.instruction_bytes + " B";
    refs.wordBytes.textContent = state.config.word_bytes + " B";
    refs.penaltyThreshold.textContent = formatPercent(state.config.penalty_share_threshold);
  }

  function controlIsValid(key, display, row) {
    var value = Number(display);
    var scale = Number(row.dataset.scale || 1);
    var number = byId(CONTROL_IDS[key][1]);
    var minimum = Number(number.min);
    var maximum = Number(number.max);
    var internal = value * scale;
    if (!Number.isFinite(value) || value < minimum || value > maximum || internal <= 0) {
      return false;
    }
    if (row.dataset.integer === "true" && !Number.isInteger(internal)) {
      return false;
    }
    return true;
  }

  function commitControl(key, source) {
    var row = rowForKey(key);
    var ids = CONTROL_IDS[key];
    var range = byId(ids[0]);
    var number = byId(ids[1]);
    var valid = controlIsValid(key, source.value, row);
    row.dataset.invalid = valid ? "false" : "true";
    source.setAttribute("aria-invalid", valid ? "false" : "true");
    if (!valid) {
      return;
    }
    var scale = Number(row.dataset.scale || 1);
    state.config[key] = Number(source.value) * scale;
    state.config.name = "custom";
    if (source === range) {
      number.value = source.value;
    } else {
      range.value = source.value;
    }
    number.setAttribute("aria-invalid", "false");
    range.setAttribute("aria-invalid", "false");
    render();
  }

  function initControls() {
    Object.keys(CONTROL_IDS).forEach(function (key) {
      var ids = CONTROL_IDS[key];
      var range = byId(ids[0]);
      var number = byId(ids[1]);
      range.addEventListener("input", function () {
        commitControl(key, range);
      });
      number.addEventListener("input", function () {
        commitControl(key, number);
      });
      number.addEventListener("change", function () {
        var row = rowForKey(key);
        if (controlIsValid(key, number.value, row)) {
          number.value = displayValueFor(row, state.config);
        }
      });
    });
  }

  function applyPreset(name) {
    var preset = data.configs.find(function (config) {
      return config.name === name;
    });
    if (!preset) {
      throw new RangeError("unknown preset " + name);
    }
    state.config = clone(preset);
    state.activePresetName = name;
    writeControlValues(state.config);
    render();
  }

  function renderWorkload() {
    var workload = currentWorkload();
    refs.workloadModel.textContent = "MODEL " + workload.model + " / " +
      workload.lanes + (workload.lanes === 1 ? " LANE" : " LANES");
    refs.profileKind.textContent = (workload.kind || "unclassified").toUpperCase();
    refs.measuredSteps.textContent = formatInteger(workload.steps);
    refs.measuredMemory.textContent = formatCompact(workload.word_reads) + " / " +
      formatCompact(workload.word_writes);
    refs.measuredRedirects.textContent = formatInteger(workload.pc_redirects);
    refs.measuredCode.textContent = formatBytes(workload.code_bytes);
    refs.measuredLanes.textContent = String(workload.lanes);
    refs.measuredControl.textContent = formatInteger(workload.control_ops);
  }

  function renderMetrics(projection) {
    refs.cyclesValue.textContent = formatInteger(projection.cyclesProxy);
    refs.cyclesDetail.textContent = "critical floor " + formatInteger(projection.baseCycles);
    refs.timeValue.textContent = formatTime(projection.timeAtFreq);
    refs.timeDetail.textContent = "at " + decimalFormatter.format(state.config.frequency_hz / 1e9) + " GHz";
    refs.bandwidthValue.textContent = formatBandwidth(projection.bandwidthReq);
    refs.bandwidthDetail.textContent = formatBytes(projection.logicalBytes) + " logical traffic";
    var sramState = projection.sramFit ? "good" : "bad";
    var sramText = projection.sramFit ? "FIT" : "OVERFLOW";
    refs.sramValue.textContent = sramText;
    refs.sramDetail.textContent = formatBytes(projection.sramRequiredBytes) + " required / " +
      formatBytes(state.config.sram_bytes) + " available";
    refs.sramValue.closest(".metric").dataset.state = sramState;
    refs.bottleneckValue.textContent = BOTTLENECK_LABELS[projection.bottleneck] || projection.bottleneck;
    refs.bottleneckDetail.textContent = projection.primaryDiagnostic
      ? projection.primaryDiagnostic.detail
      : "no capacity, bandwidth, port, or penalty flag";
    var bottleneckState = projection.primaryDiagnostic
      ? projection.primaryDiagnostic.severity === "critical" ? "bad" : "warn"
      : "good";
    refs.bottleneckValue.closest(".metric").dataset.state = bottleneckState;
    if (currentWorkload().model === 4) {
      refs.laneValue.textContent = formatPercent(projection.utilization);
      refs.laneDetail.textContent = formatInteger(currentWorkload().data_lane_ops) + " active / " +
        formatInteger(currentWorkload().lane_slots) + " data slots";
      refs.laneValue.closest(".metric").dataset.state =
        projection.utilization < state.config.lane_utilization_threshold ? "warn" : "good";
    } else {
      refs.laneValue.textContent = "N/A";
      refs.laneDetail.textContent = "SIMD utilization applies to model 4";
      refs.laneValue.closest(".metric").dataset.state = "";
    }
  }

  function widthPercent(value, total) {
    return total ? clamp((value / total) * 100, 0, 100) : 0;
  }

  function renderResources(projection) {
    var total = Math.max(projection.cyclesProxy, 1);
    refs.totalCycles.textContent = formatInteger(projection.cyclesProxy) + " CYCLES";
    refs.baseShare.textContent = formatPercent(projection.baseCycles / total) + " FLOOR";
    refs.compositionBase.style.width = widthPercent(projection.baseCycles, total) + "%";
    refs.compositionRedirect.style.width = widthPercent(projection.redirectPenaltyCycles, total) + "%";
    refs.compositionPatch.style.width = widthPercent(projection.patchPenaltyCycles, total) + "%";
    refs.compositionControl.style.width = widthPercent(projection.controlPenaltyCycles, total) + "%";
    refs.legendBase.textContent = formatInteger(projection.baseCycles);
    refs.legendRedirect.textContent = formatInteger(projection.redirectPenaltyCycles);
    refs.legendPatch.textContent = formatInteger(projection.patchPenaltyCycles);
    refs.legendControl.textContent = formatInteger(projection.controlPenaltyCycles);

    var values = {
      issue: projection.issueCycles,
      fetch: projection.fetchCycles,
      read: projection.readPortCycles,
      write: projection.writePortCycles,
      redirects: projection.redirectPenaltyCycles,
      patches: projection.patchPenaltyCycles,
      control: projection.controlPenaltyCycles
    };
    RESOURCE_KEYS.forEach(function (key) {
      var row = refs.resourceRows.querySelector('[data-resource="' + key + '"]');
      var value = values[key];
      row.querySelector(".resource-track i").style.width = widthPercent(value, total) + "%";
      row.querySelector(".resource-value").textContent = formatInteger(value) + " / " +
        formatPercent(value / total);
      var isBaseBinding = key === "issue" || key === "fetch" || key === "read" || key === "write";
      row.classList.toggle("binding", isBaseBinding && value === projection.baseCycles);
    });
  }

  function diagnosticLabel(kind) {
    return BOTTLENECK_LABELS[kind] || kind.replace(/-/g, " ").toUpperCase();
  }

  function renderDiagnostics(projection) {
    refs.diagnosticList.textContent = "";
    refs.diagnosticCount.textContent = projection.diagnostics.length + " FLAGS";
    if (!projection.diagnostics.length) {
      var balanced = document.createElement("li");
      balanced.dataset.severity = "good";
      var balancedTitle = document.createElement("strong");
      balancedTitle.textContent = "BALANCED";
      var balancedDetail = document.createElement("span");
      balancedDetail.textContent = "No capacity, bandwidth, port, lane, or penalty threshold is binding.";
      balanced.appendChild(balancedTitle);
      balanced.appendChild(balancedDetail);
      refs.diagnosticList.appendChild(balanced);
      return;
    }
    projection.diagnostics.slice().sort(function (left, right) {
      return right.priority - left.priority || right.score - left.score;
    }).forEach(function (item) {
      var row = document.createElement("li");
      row.dataset.severity = item.severity;
      var title = document.createElement("strong");
      title.textContent = diagnosticLabel(item.kind) + " / " + item.severity.toUpperCase();
      var detail = document.createElement("span");
      detail.textContent = item.detail;
      row.appendChild(title);
      row.appendChild(detail);
      refs.diagnosticList.appendChild(row);
    });
  }

  function renderComparison(projection) {
    refs.comparisonBody.textContent = "";
    data.configs.forEach(function (config) {
      var candidate = project(currentWorkload(), config);
      var row = document.createElement("tr");
      row.dataset.preset = config.name;
      if (config.name === state.activePresetName && state.config.name !== "custom") {
        row.className = "active";
      }
      [
        config.name.replace(/_/g, " ").toUpperCase(),
        formatInteger(candidate.cyclesProxy),
        formatTime(candidate.timeAtFreq),
        formatBandwidth(candidate.bandwidthReq),
        candidate.sramFit ? "FIT" : "OVER",
        diagnosticLabel(candidate.bottleneck)
      ].forEach(function (text, index) {
        var cell = document.createElement("td");
        cell.textContent = text;
        if (index === 4) {
          cell.dataset.state = candidate.sramFit ? "good" : "bad";
        }
        row.appendChild(cell);
      });
      refs.comparisonBody.appendChild(row);
    });
  }

  function render() {
    var workload = currentWorkload();
    state.activePresetName = findPreset();
    if (state.activePresetName) {
      var preset = data.configs.find(function (config) {
        return config.name === state.activePresetName;
      });
      state.config.name = preset.name;
    } else {
      state.config.name = "custom";
    }
    state.projection = project(workload, state.config);
    refs.activePreset.textContent = state.activePresetName
      ? state.activePresetName.replace(/_/g, " ").toUpperCase()
      : "CUSTOM";
    document.querySelectorAll(".preset-button").forEach(function (button) {
      button.classList.toggle("active", button.dataset.preset === state.activePresetName);
    });
    renderWorkload();
    renderMetrics(state.projection);
    renderResources(state.projection);
    renderDiagnostics(state.projection);
    renderComparison(state.projection);
    refs.instructionBytes.textContent = state.config.instruction_bytes + " B";
    refs.wordBytes.textContent = state.config.word_bytes + " B";
    refs.penaltyThreshold.textContent = formatPercent(state.config.penalty_share_threshold);
  }

  function closeEnough(actual, expected) {
    var tolerance = Math.max(1e-12, Math.abs(expected) * 1e-10);
    return Math.abs(actual - expected) <= tolerance;
  }

  function setTestResult(pass, detail) {
    refs.testState.dataset.state = pass ? "pass" : "fail";
    refs.testStateValue.textContent = pass ? "PASS" : "FAIL";
    refs.diagnosticResult.textContent = detail;
  }

  function runSelfTest() {
    var failures = [];
    if (data.schema !== "oisc-web-design-data-v1") {
      failures.push("unexpected data schema");
    }
    if (!data.workloads.length || !data.configs.length) {
      failures.push("empty workload or preset set");
    }
    var configs = {};
    var workloads = {};
    data.configs.forEach(function (config) {
      configs[config.name] = config;
    });
    data.workloads.forEach(function (workload) {
      workloads[workload.case] = workload;
    });
    data.fixtures.forEach(function (fixture) {
      var workload = workloads[fixture.workload];
      var config = configs[fixture.config];
      if (!workload || !config) {
        failures.push("missing fixture source " + fixture.workload + "/" + fixture.config);
        return;
      }
      try {
        var actual = project(workload, config);
        var checks = {
          cycles_proxy: [actual.cyclesProxy, fixture.cycles_proxy],
          time_at_freq: [actual.timeAtFreq, fixture.time_at_freq],
          logical_bytes: [actual.logicalBytes, fixture.logical_bytes],
          bandwidth_req: [actual.bandwidthReq, fixture.bandwidth_req],
          sram_required_bytes: [actual.sramRequiredBytes, fixture.sram_required_bytes],
          issue_cycles: [actual.issueCycles, fixture.issue_cycles],
          fetch_cycles: [actual.fetchCycles, fixture.fetch_cycles],
          read_port_cycles: [actual.readPortCycles, fixture.read_port_cycles],
          write_port_cycles: [actual.writePortCycles, fixture.write_port_cycles],
          redirect_penalty_cycles: [actual.redirectPenaltyCycles, fixture.redirect_penalty_cycles],
          patch_penalty_cycles: [actual.patchPenaltyCycles, fixture.patch_penalty_cycles],
          control_penalty_cycles: [actual.controlPenaltyCycles, fixture.control_penalty_cycles]
        };
        Object.keys(checks).forEach(function (key) {
          if (!closeEnough(checks[key][0], checks[key][1])) {
            failures.push(fixture.workload + "/" + fixture.config + " " + key);
          }
        });
        if (actual.bottleneck !== fixture.bottleneck) {
          failures.push(
            fixture.workload + "/" + fixture.config +
            " bottleneck " + actual.bottleneck + " != " + fixture.bottleneck
          );
        }
      } catch (error) {
        failures.push(fixture.workload + "/" + fixture.config + ": " + error.message);
      }
    });
    var pass = failures.length === 0;
    setTestResult(
      pass,
      pass
        ? "SELF-TEST PASS " + data.fixtures.length + "/" + data.fixtures.length
        : "SELF-TEST FAIL " + failures.length
    );
    global.console[pass ? "info" : "error"](
      "OISC design bench self-test",
      pass ? "PASS" : failures
    );
    return {
      pass: pass,
      checks: data.fixtures.length,
      failures: failures
    };
  }

  function initialize() {
    cacheRefs();
    initPresetButtons();
    initWorkloadSelect();
    initControls();
    if (!state.activePresetName) {
      state.activePresetName = "balanced";
    }
    writeControlValues(state.config);
    refs.projectionEquation.textContent =
      "max(issue, fetch, read, write) + redirect + patch + control";
    refs.selfTestButton.addEventListener("click", runSelfTest);
    render();
    runSelfTest();
  }

  global.OISCDesignLab = {
    version: "1.0.0",
    data: data,
    calculate: function (workloadCase, config) {
      var workload = workloadCase;
      if (typeof workloadCase === "string") {
        workload = data.workloads.find(function (candidate) {
          return candidate.case === workloadCase;
        });
      }
      return project(workload, config || state.config);
    },
    applyPreset: applyPreset,
    selectWorkload: function (workloadCase) {
      var index = data.workloads.findIndex(function (candidate) {
        return candidate.case === workloadCase;
      });
      if (index < 0) {
        throw new RangeError("unknown workload " + workloadCase);
      }
      state.workloadIndex = index;
      refs.workloadSelect.value = String(index);
      render();
    },
    getState: function () {
      return {
        workload: currentWorkload().case,
        config: clone(state.config),
        preset: state.activePresetName,
        projection: clone(state.projection)
      };
    },
    runSelfTest: runSelfTest
  };

  initialize();
})(window);
