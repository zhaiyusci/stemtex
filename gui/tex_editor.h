#pragma once

#include <QKeyEvent>
#include <QKeySequence>
#include <QMimeData>
#include <QPainter>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSyntaxHighlighter>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>

#include <algorithm>

namespace stemtex {

class TexHighlighter final : public QSyntaxHighlighter {
 public:
  explicit TexHighlighter(QTextDocument *document) : QSyntaxHighlighter(document) {}

 protected:
  void highlightBlock(const QString &text) override {
    static const QRegularExpression tokens(QStringLiteral(R"(\\(?:[a-zA-Z@]+|.)|%.*|[{}\[\]()$#^_&~])"));
    auto matches = tokens.globalMatch(text);
    while (matches.hasNext()) {
      const auto match = matches.next();
      const QChar first = text.at(match.capturedStart());
      QTextCharFormat format;
      if (first == QLatin1Char('\\')) {
        format.setForeground(QColor(0, 92, 175));
      } else if (first == QLatin1Char('%')) {
        format.setForeground(QColor(100, 104, 112));
      } else if (QStringView(u"{}[]()").contains(first)) {
        format.setForeground(QColor(100, 70, 160));
      } else {
        format.setForeground(QColor(20, 120, 70));
      }
      setFormat(match.capturedStart(), match.capturedLength(), format);
    }
  }
};

class TexEditor final : public QPlainTextEdit {
 public:
  explicit TexEditor(QWidget *parent)
      : QPlainTextEdit(parent), gutter_(new QWidget(this)) {
    setFont(QFont(QStringLiteral("Consolas"), 11));
    setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    setTabStopDistance(kIndentWidth * QFontMetricsF(font()).horizontalAdvance(QLatin1Char(' ')));
    new TexHighlighter(document());

    gutter_->installEventFilter(this);
    connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { updateGutterGeometry(); });
    connect(this, &QPlainTextEdit::updateRequest, gutter_, [this](const QRect &rect, int dy) {
      if (dy != 0) gutter_->scroll(0, dy);
      else gutter_->update(0, rect.y(), gutter_->width(), rect.height());
    });
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, [this] { highlightCursor(); });
    connect(this, &QPlainTextEdit::textChanged, this, [this] {
      if (!folds_.isEmpty()) applyFolds();
      highlightCursor();
      gutter_->update();
    });
    updateGutterGeometry();
    highlightCursor();
  }

  QString snippet() const {
    // QTextDocument::toPlainText also converts nonbreaking spaces to spaces.
    return document()->toRawText().replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
  }

 protected:
  QMimeData *createMimeDataFromSelection() const override {
    auto *mime = new QMimeData;
    mime->setText(textCursor().selectedText().replace(QChar::ParagraphSeparator, QLatin1Char('\n')));
    return mime;
  }

  void resizeEvent(QResizeEvent *event) override {
    QPlainTextEdit::resizeEvent(event);
    updateGutterGeometry();
  }

  bool eventFilter(QObject *object, QEvent *event) override {
    if (object == gutter_ && event->type() == QEvent::Paint) {
      paintGutter();
      return true;
    }
    if (object == gutter_ && event->type() == QEvent::MouseButtonPress) {
      const auto *mouse = static_cast<QMouseEvent *>(event);
      if (mouse->button() == Qt::LeftButton && mouse->position().x() >= gutter_->width() - kFoldWidth) {
        toggleFold(cursorForPosition(QPoint(0, qRound(mouse->position().y()))).block());
        return true;
      }
    }
    return QPlainTextEdit::eventFilter(object, event);
  }

  void keyPressEvent(QKeyEvent *event) override {
    if (!isReadOnly() && event->matches(QKeySequence::InsertParagraphSeparator)) {
      QTextCursor cursor = textCursor();
      const QString text = cursor.block().text().left(cursor.positionInBlock());
      qsizetype indent = 0;
      while (indent < text.size() && (text.at(indent) == QLatin1Char(' ') || text.at(indent) == QLatin1Char('\t')))
        ++indent;
      cursor.beginEditBlock();
      cursor.insertBlock();
      cursor.insertText(text.left(indent));
      cursor.endEditBlock();
      setTextCursor(cursor);
      return;
    }
    const bool tab = event->key() == Qt::Key_Tab && event->modifiers() == Qt::NoModifier;
    const bool backtab = event->key() == Qt::Key_Backtab && event->modifiers() == Qt::ShiftModifier;
    if (!isReadOnly() && (tab || backtab)) {
      indentSelection(backtab);
      return;
    }
    QPlainTextEdit::keyPressEvent(event);
  }

 private:
  static constexpr int kIndentWidth = 2;
  static constexpr int kFoldWidth = 18;

  struct FoldRange {
    QTextCursor start;
    QTextCursor end;
  };

  QList<FoldRange>::const_iterator foldAt(const QTextBlock &block) const {
    return std::find_if(folds_.cbegin(), folds_.cend(), [&block](const FoldRange &fold) {
      return fold.start.block() == block;
    });
  }

  // Scan control sequences as units, which distinguishes \% from a comment
  // and \\ from the first half of an escaped brace or comment.
  static QString codeOnly(QString text) {
    static const QRegularExpression escapes(QStringLiteral(R"(\\.|%)"));
    auto matches = escapes.globalMatch(text);
    while (matches.hasNext()) {
      const auto match = matches.next();
      if (text.at(match.capturedStart()) == QLatin1Char('%')) {
        text.truncate(match.capturedStart());
        break;
      }
    }
    return text;
  }

  void updateGutterGeometry() {
    const int digits = qMax(4, QString::number(blockCount()).size());
    const int width = 8 + fontMetrics().horizontalAdvance(QLatin1Char('9')) * digits + kFoldWidth;
    if (viewportMargins().left() != width) setViewportMargins(width, 0, 0, 0);
    const QRect area = contentsRect();
    gutter_->setGeometry(area.left(), area.top(), width, area.height());
  }

  void paintGutter() {
    QPainter painter(gutter_);
    painter.fillRect(gutter_->rect(), palette().brush(QPalette::AlternateBase));
    painter.setPen(palette().color(QPalette::Text));
    painter.setFont(font());
    const int numberWidth = gutter_->width() - kFoldWidth;
    for (QTextBlock block = firstVisibleBlock(); block.isValid(); block = block.next()) {
      const qreal top = blockBoundingGeometry(block).translated(contentOffset()).top();
      if (top >= gutter_->height()) break;
      if (!block.isVisible()) continue;
      const int y = qRound(top);
      const int height = fontMetrics().height();
      painter.drawText(0, y, numberWidth - 4, height, Qt::AlignRight, QString::number(block.blockNumber() + 1));
      if (environmentStart(block).isEmpty()) continue;
      const bool collapsed = foldAt(block) != folds_.cend();
      painter.drawText(numberWidth, y, kFoldWidth, height, Qt::AlignCenter, collapsed ? "+" : "−");
    }
  }

  static QString environmentStart(const QTextBlock &block) {
    static const QRegularExpression begin(QStringLiteral(R"(^\s*\\begin\s*\{([^{}]+)\})"));
    return begin.match(block.text()).captured(1);
  }

  QTextBlock environmentEnd(const QTextBlock &start) const {
    const QString environment = environmentStart(start);
    if (environment.isEmpty()) return {};
    static const QRegularExpression delimiters(QStringLiteral(R"(\\(?:[a-zA-Z@]+|.))"));
    const QRegularExpression name(QStringLiteral(R"(\s*\{(%1)\})").arg(QRegularExpression::escape(environment)));
    int depth = 0;
    for (QTextBlock block = start; block.isValid(); block = block.next()) {
      const auto code = codeOnly(block.text());
      auto matches = delimiters.globalMatch(code);
      while (matches.hasNext()) {
        const auto match = matches.next();
        const QString command = match.captured();
        if (command != QStringLiteral("\\begin") && command != QStringLiteral("\\end")) continue;
        if (!name.match(code, match.capturedEnd(), QRegularExpression::NormalMatch,
                        QRegularExpression::AnchorAtOffsetMatchOption).hasMatch()) continue;
        depth += command == QStringLiteral("\\begin") ? 1 : -1;
        if (depth == 0) return block;
      }
    }
    return {};
  }

  void toggleFold(const QTextBlock &start) {
    const auto existing = foldAt(start);
    if (existing != folds_.cend()) {
      folds_.erase(existing);
    } else {
      const QTextBlock end = environmentEnd(start);
      if (!end.isValid() || end == start) return;
      const QTextBlock cursorBlock = textCursor().block();
      if (cursorBlock.position() > start.position() && cursorBlock.position() <= end.position())
        setTextCursor(QTextCursor(start));
      folds_.append({QTextCursor(start), QTextCursor(end)});
    }
    applyFolds();
  }

  void applyFolds() {
    // Cursors move with the document. Retain a fold only while its marked
    // blocks still start and end the same environment.
    folds_.removeIf([this](const FoldRange &fold) {
      const QTextBlock start = fold.start.block();
      const QTextBlock end = environmentEnd(start);
      return !end.isValid() || end == start || end != fold.end.block();
    });
    int lastHidden = -1;
    bool visibilityChanged = false;
    for (QTextBlock block = document()->begin(); block.isValid(); block = block.next()) {
      const bool hidden = block.position() <= lastHidden;
      if (block.isVisible() == hidden) {
        block.setVisible(!hidden);
        block.setLineCount(hidden ? 0 : 1);
        visibilityChanged = true;
      }
      const auto fold = foldAt(block);
      if (fold != folds_.cend()) lastHidden = qMax(lastHidden, fold->end.block().position());
    }
    if (visibilityChanged) {
      document()->markContentsDirty(0, document()->characterCount());
      viewport()->update();
    }
    gutter_->update();
  }

  void indentSelection(bool backtab) {
    QTextCursor cursor = textCursor();
    const int first = cursor.selectionStart();
    const int end = cursor.selectionEnd();
    const QTextBlock firstBlock = document()->findBlock(first);
    const bool multiline = document()->findBlock(end) != firstBlock;
    if (!backtab && !multiline) {
      const int column = first - firstBlock.position();
      cursor.insertText(QString(kIndentWidth - column % kIndentWidth, QLatin1Char(' ')));
      setTextCursor(cursor);
      return;
    }

    const QTextBlock last = document()->findBlock(first == end ? end : end - 1);
    QTextCursor edit(document());
    edit.beginEditBlock();
    for (QTextBlock block = firstBlock; block.isValid(); block = block.next()) {
      edit.setPosition(block.position());
      if (backtab) {
        const QString text = block.text();
        if (text.startsWith(QLatin1Char('\t'))) {
          edit.deleteChar();
        } else {
          int remove = 0;
          while (remove < kIndentWidth && remove < text.size() && text.at(remove) == QLatin1Char(' '))
            ++remove;
          edit.setPosition(block.position() + remove, QTextCursor::KeepAnchor);
          edit.removeSelectedText();
        }
      } else {
        edit.insertText(QString(kIndentWidth, QLatin1Char(' ')));
      }
      if (block == last) break;
    }
    edit.endEditBlock();
    setTextCursor(cursor);
  }

  static constexpr QStringView kOpening = u"{[(";
  static constexpr QStringView kClosing = u"}])";

  // Scan only TeX source characters, skipping control symbols and comments.
  static QList<qsizetype> braces(const QTextBlock &block) {
    static const QRegularExpression tokens(QStringLiteral(R"(\\.|%.*|[{}\[\]()])"));
    QList<qsizetype> result;
    const QString text = block.text();
    auto matches = tokens.globalMatch(text);
    while (matches.hasNext()) {
      const auto match = matches.next();
      const QChar ch = text.at(match.capturedStart());
      if (kOpening.contains(ch) || kClosing.contains(ch)) result.append(match.capturedStart());
    }
    return result;
  }

  int matchingBrace(const QTextBlock &first, qsizetype offset, QChar brace) const {
    const int index = kOpening.indexOf(brace);
    const bool forward = index >= 0;
    const QChar closing = forward ? kClosing.at(index) : kOpening.at(kClosing.indexOf(brace));
    int depth = 1;
    for (QTextBlock block = first; block.isValid(); block = forward ? block.next() : block.previous()) {
      const QString text = block.text();
      const auto positions = braces(block);
      for (qsizetype step = 0; step < positions.size(); ++step) {
        const auto pos = positions.at(forward ? step : positions.size() - step - 1);
        if (block == first && (forward ? pos <= offset : pos >= offset)) continue;
        const QChar ch = text.at(pos);
        if (ch == brace) ++depth;
        if (ch == closing && --depth == 0) return block.position() + pos;
      }
    }
    return -1;
  }

  void highlightCursor() {
    if (isReadOnly()) {
      setExtraSelections({});
      return;
    }
    QTextEdit::ExtraSelection line;
    line.format.setBackground(palette().brush(QPalette::AlternateBase));
    line.format.setProperty(QTextFormat::FullWidthSelection, true);
    line.cursor = textCursor();
    line.cursor.clearSelection();
    QList<QTextEdit::ExtraSelection> selections{line};
    const QTextBlock block = line.cursor.block();
    const auto positions = braces(block);
    const int cursor = line.cursor.positionInBlock();
    const qsizetype start = positions.contains(cursor) ? cursor : cursor - 1;
    if (positions.contains(start)) {
      const int partner = matchingBrace(block, start, block.text().at(start));
      for (int pos : {block.position() + static_cast<int>(start), partner}) {
        if (pos < 0) continue;
        QTextEdit::ExtraSelection mark;
        mark.cursor = QTextCursor(document());
        mark.cursor.setPosition(pos);
        mark.cursor.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor);
        mark.format.setForeground(palette().brush(QPalette::HighlightedText));
        mark.format.setBackground(palette().brush(QPalette::Highlight));
        selections.append(mark);
      }
    }
    setExtraSelections(selections);
  }

  QWidget *gutter_;
  QList<FoldRange> folds_;
};

}  // namespace stemtex
