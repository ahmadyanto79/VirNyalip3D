(function (global) {
  'use strict';

  function VirAudio() {
    this.ctx = null;
    this.master = null;
    this.muted = false;
    this.ready = false;

    this.engOsc1 = null;
    this.engOsc2 = null;
    this.engFilter = null;
    this.engGain = null;

    this.turboOsc = null;
    this.turboGain = null;

    this.hornOsc1 = null;
    this.hornOsc2 = null;
    this.hornGain = null;

    this.rainGain = null;
    this.rainFilter = null;
    this.noiseBuffer = null;
  }

  VirAudio.prototype.init = function () {
    if (this.ready) {
      if (this.ctx && this.ctx.state === 'suspended') {
        this.ctx.resume().catch(function () {});
      }
      return;
    }
    var AudioCtx = window.AudioContext || window.webkitAudioContext;
    if (!AudioCtx) return;

    var ctx = new AudioCtx();
    this.ctx = ctx;

    var master = ctx.createGain();
    master.gain.value = this.muted ? 0 : 0.72;
    master.connect(ctx.destination);
    this.master = master;

    // Pre-generate 2 seconds of smooth white/pink noise for rain, thunder & whoosh
    var bufLen = ctx.sampleRate * 2;
    var nBuf = ctx.createBuffer(1, bufLen, ctx.sampleRate);
    var ch = nBuf.getChannelData(0);
    var b0 = 0, b1 = 0, b2 = 0;
    for (var i = 0; i < bufLen; i++) {
      var w = Math.random() * 2 - 1;
      b0 = 0.997 * b0 + w * 0.029;
      b1 = 0.985 * b1 + w * 0.032;
      b2 = 0.950 * b2 + w * 0.048;
      ch[i] = Math.max(-1, Math.min(1, (b0 + b1 + b2 + w * 0.22) * 0.8));
    }
    this.noiseBuffer = nBuf;

    // 1. Sporty Dual-Oscillator Engine
    var engFilter = ctx.createBiquadFilter();
    engFilter.type = 'lowpass';
    engFilter.frequency.value = 320;
    engFilter.Q.value = 2.4;

    var engGain = ctx.createGain();
    engGain.gain.value = 0.001;

    var osc1 = ctx.createOscillator();
    osc1.type = 'sawtooth';
    osc1.frequency.value = 62;

    var osc2 = ctx.createOscillator();
    osc2.type = 'triangle';
    osc2.frequency.value = 124;

    osc1.connect(engFilter);
    osc2.connect(engFilter);
    engFilter.connect(engGain);
    engGain.connect(master);
    osc1.start();
    osc2.start();

    this.engOsc1 = osc1;
    this.engOsc2 = osc2;
    this.engFilter = engFilter;
    this.engGain = engGain;

    // 2. Turbo / Nitro Spool Whine
    var tOsc = ctx.createOscillator();
    tOsc.type = 'sine';
    tOsc.frequency.value = 880;
    var tGain = ctx.createGain();
    tGain.gain.value = 0;
    tOsc.connect(tGain);
    tGain.connect(master);
    tOsc.start();
    this.turboOsc = tOsc;
    this.turboGain = tGain;

    // 3. Dual-Tone Indonesian Car Horn (415Hz + 523Hz)
    var hFilter = ctx.createBiquadFilter();
    hFilter.type = 'bandpass';
    hFilter.frequency.value = 950;
    hFilter.Q.value = 1.2;
    var hGain = ctx.createGain();
    hGain.gain.value = 0;

    var h1 = ctx.createOscillator();
    h1.type = 'sawtooth';
    h1.frequency.value = 415;
    var h2 = ctx.createOscillator();
    h2.type = 'sawtooth';
    h2.frequency.value = 523.25;

    h1.connect(hFilter);
    h2.connect(hFilter);
    hFilter.connect(hGain);
    hGain.connect(master);
    h1.start();
    h2.start();
    this.hornOsc1 = h1;
    this.hornOsc2 = h2;
    this.hornGain = hGain;

    // 4. Continuous Looping Rain Ambience
    var rainSrc = ctx.createBufferSource();
    rainSrc.buffer = nBuf;
    rainSrc.loop = true;
    var rFilter = ctx.createBiquadFilter();
    rFilter.type = 'bandpass';
    rFilter.frequency.value = 1150;
    rFilter.Q.value = 0.6;
    var rGain = ctx.createGain();
    rGain.gain.value = 0;
    rainSrc.connect(rFilter);
    rFilter.connect(rGain);
    rGain.connect(master);
    rainSrc.start();
    this.rainFilter = rFilter;
    this.rainGain = rGain;

    this.ready = true;
  };

  VirAudio.prototype.setMuted = function (m) {
    this.muted = !!m;
    if (this.master && this.ctx) {
      this.master.gain.setTargetAtTime(this.muted ? 0 : 0.72, this.ctx.currentTime, 0.04);
    }
  };

  VirAudio.prototype.update = function (speedMs, boosting, hornOn, rainFactor, gameOver) {
    if (!this.ready || !this.ctx || this.ctx.state !== 'running') return;
    var now = this.ctx.currentTime;
    var kmh = Math.max(0, speedMs * 3.6);
    var gearSpan = 42;
    var gearFrac = (kmh % gearSpan) / gearSpan;
    var rpm = gameOver ? 0.05 : Math.min(1.18, 0.24 + gearFrac * 0.62 + (kmh / 260) * 0.25);

    var baseFreq = 46 + rpm * 138;
    this.engOsc1.frequency.setTargetAtTime(baseFreq, now, 0.04);
    this.engOsc2.frequency.setTargetAtTime(baseFreq * 2.02, now, 0.04);
    this.engFilter.frequency.setTargetAtTime(220 + rpm * 680 + (boosting ? 350 : 0), now, 0.05);
    this.engGain.gain.setTargetAtTime(gameOver ? 0.001 : (0.14 + (boosting ? 0.07 : 0)), now, 0.06);

    this.turboOsc.frequency.setTargetAtTime(760 + rpm * 980, now, 0.05);
    this.turboGain.gain.setTargetAtTime((boosting && !gameOver) ? 0.055 : 0.0001, now, 0.05);

    this.hornGain.gain.setTargetAtTime((hornOn && !gameOver) ? 0.22 : 0.0001, now, 0.015);

    this.rainGain.gain.setTargetAtTime(rainFactor * 0.28, now, 0.15);
    this.rainFilter.frequency.setTargetAtTime(850 + rainFactor * 750, now, 0.15);
  };

  VirAudio.prototype.playWhoosh = function (combo) {
    if (!this.ready || !this.ctx || this.muted) return;
    var ctx = this.ctx, now = ctx.currentTime;
    var src = ctx.createBufferSource();
    src.buffer = this.noiseBuffer;
    var f = ctx.createBiquadFilter();
    f.type = 'bandpass';
    f.frequency.setValueAtTime(1400, now);
    f.frequency.exponentialRampToValueAtTime(320, now + 0.26);
    var g = ctx.createGain();
    g.gain.setValueAtTime(0.01, now);
    g.gain.linearRampToValueAtTime(0.24, now + 0.05);
    g.gain.exponentialRampToValueAtTime(0.001, now + 0.28);
    src.connect(f); f.connect(g); g.connect(this.master);
    src.start(now); src.stop(now + 0.30);

    // Subtle rising combo chime
    var osc = ctx.createOscillator();
    osc.type = 'sine';
    var pitch = 660 + Math.min(combo, 8) * 75;
    osc.frequency.setValueAtTime(pitch, now);
    osc.frequency.exponentialRampToValueAtTime(pitch * 1.25, now + 0.16);
    var cg = ctx.createGain();
    cg.gain.setValueAtTime(0.11, now);
    cg.gain.exponentialRampToValueAtTime(0.001, now + 0.18);
    osc.connect(cg); cg.connect(this.master);
    osc.start(now); osc.stop(now + 0.20);
  };

  VirAudio.prototype.playThunder = function () {
    if (!this.ready || !this.ctx || this.muted) return;
    var ctx = this.ctx, now = ctx.currentTime;
    var src = ctx.createBufferSource();
    src.buffer = this.noiseBuffer;
    var f = ctx.createBiquadFilter();
    f.type = 'lowpass';
    f.frequency.setValueAtTime(190, now);
    f.frequency.exponentialRampToValueAtTime(48, now + 1.8);
    var g = ctx.createGain();
    g.gain.setValueAtTime(0.01, now);
    g.gain.linearRampToValueAtTime(0.62, now + 0.08);
    g.gain.exponentialRampToValueAtTime(0.001, now + 1.9);
    src.connect(f); f.connect(g); g.connect(this.master);
    src.start(now); src.stop(now + 1.95);
  };

  VirAudio.prototype.playCrash = function () {
    if (!this.ready || !this.ctx || this.muted) return;
    var ctx = this.ctx, now = ctx.currentTime;
    var src = ctx.createBufferSource();
    src.buffer = this.noiseBuffer;
    var f = ctx.createBiquadFilter();
    f.type = 'lowpass';
    f.frequency.setValueAtTime(950, now);
    f.frequency.exponentialRampToValueAtTime(120, now + 0.55);
    var g = ctx.createGain();
    g.gain.setValueAtTime(0.55, now);
    g.gain.exponentialRampToValueAtTime(0.001, now + 0.60);
    src.connect(f); f.connect(g); g.connect(this.master);
    src.start(now); src.stop(now + 0.62);

    var sub = ctx.createOscillator();
    sub.type = 'triangle';
    sub.frequency.setValueAtTime(135, now);
    sub.frequency.exponentialRampToValueAtTime(28, now + 0.42);
    var sg = ctx.createGain();
    sg.gain.setValueAtTime(0.48, now);
    sg.gain.exponentialRampToValueAtTime(0.001, now + 0.45);
    sub.connect(sg); sg.connect(this.master);
    sub.start(now); sub.stop(now + 0.46);
  };

  global.VirAudio = VirAudio;
})(window);
