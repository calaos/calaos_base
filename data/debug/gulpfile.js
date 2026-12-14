var gulp = require('gulp');
var fs = require('fs');
var path = require('path');
var stream = require('stream');
var cleanCSS = require('gulp-clean-css');
var htmlmin = require('gulp-html-minifier-terser');
var terser = require('gulp-terser');
var concat = require('gulp-concat');
var browserSync = require('browser-sync').create();

// Vendor bundles, in the order of the <!-- build:... --> blocks of app/*.html.
// The html task fails if a block no longer lists exactly these files.
var vendor = {
    'styles/vendor.css': [
        'node_modules/bootstrap/dist/css/bootstrap.css',
        'node_modules/highlight.js/styles/base16/humanoid-light.css'
    ],
    'scripts/vendor.js': [
        'node_modules/jquery/dist/jquery.js',
        'node_modules/bootstrap/dist/js/bootstrap.bundle.js'
    ]
};

// Clean dist folder. dist/Makefile.am is hand-written and tracked: keep it.
gulp.task('clean', function (done) {
    if (fs.existsSync('dist')) {
        fs.readdirSync('dist')
            .filter(function (name) { return name !== 'Makefile.am'; })
            .forEach(function (name) {
                fs.rmSync(path.join('dist', name), { recursive: true, force: true });
            });
    }
    done();
});

// pipeline, not .pipe(): a cleanCSS/terser error must reach gulp as a failure.
gulp.task('vendor-css', function (done) {
    stream.pipeline(
        gulp.src(vendor['styles/vendor.css']),
        concat('vendor.css'),
        cleanCSS(),
        gulp.dest('dist/styles'),
        done);
});

gulp.task('vendor-js', function (done) {
    stream.pipeline(
        gulp.src(vendor['scripts/vendor.js']),
        concat('vendor.js'),
        terser(),
        gulp.dest('dist/scripts'),
        done);
});

// Replace each build block with a single tag pointing at its vendor bundle.
function replaceBuildBlocks() {
    var block = /<!--\s*build:(css|js)\(\.\)\s+(\S+)\s*-->([\s\S]*?)<!--\s*endbuild\s*-->/g;
    return new stream.Transform({
        objectMode: true,
        transform: function (file, enc, cb) {
            var html = file.contents.toString();
            try {
                html = html.replace(block, function (all, type, target, body) {
                    var refs = [];
                    body.replace(/(?:href|src)="\/?([^"]+)"/g, function (m, ref) { refs.push(ref); });
                    if (!vendor[target] || refs.join('\n') !== vendor[target].join('\n'))
                        throw new Error(file.relative + ': build block ' + target +
                            ' does not match the vendor list of gulpfile.js');
                    return type === 'css' ? '<link rel="stylesheet" href="' + target + '">'
                        : '<script src="' + target + '"></script>';
                });
                // A block the regex did not match (typo, missing "(.)") or a stray vendor ref.
                if (/build:|endbuild|node_modules\//.test(html))
                    throw new Error(file.relative + ': leftover build block or node_modules/ reference in output');
            } catch (err) {
                return cb(err);
            }
            file.contents = Buffer.from(html);
            cb(null, file);
        }
    });
}

// Minify CSS
gulp.task('css', function () {
    return gulp.src('app/styles/**/*.css')
        .pipe(cleanCSS())
        .pipe(gulp.dest('dist/styles'));
});

// pipeline, not .pipe(): .pipe() does not forward the replaceBuildBlocks error,
// and gulp would end the build without failing.
gulp.task('html', function (done) {
    stream.pipeline(
        gulp.src('app/**/*.html'),
        replaceBuildBlocks(),
        htmlmin({ collapseWhitespace: true }),
        gulp.dest('dist'),
        done);
});

// Minify JS
gulp.task('js', function () {
    return gulp.src('app/scripts/**/*.js')
        .pipe(terser())
        .pipe(gulp.dest('dist/scripts'));
});

// Serve files
gulp.task('serve', function () {
    browserSync.init({
        server: {
            baseDir: 'app',
            routes: {
                '/node_modules': 'node_modules'
            }
        },
        port: 9000
    });

    gulp.watch('app/styles/**/*.css').on('change', browserSync.reload);
    gulp.watch('app/scripts/**/*.js').on('change', browserSync.reload);
    gulp.watch('app/**/*.html').on('change', browserSync.reload);
});

// Build task
gulp.task('build', gulp.series('clean', gulp.parallel('css', 'js', 'vendor-css', 'vendor-js', 'html')));

// Default task
gulp.task('default', gulp.series('build', 'serve'));
